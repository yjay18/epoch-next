/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Opt-in Recall. The random per-profile secret stays in the OS key store.
//! Addresses, titles, text, search terms and exclusions are never written to
//! a plaintext Recall index. Each file has an independent nonce and tag.

use super::search::{Document, Indexed, Kind, clean};
use super::{bad, read_bytes};
use crate::{page_context, reading::Article, storage::Store};
use chacha20poly1305::{
    KeyInit, XChaCha20Poly1305, XNonce,
    aead::{Aead, Payload},
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;
use uuid::Uuid;
use zeroize::Zeroizing;

const SETTINGS: &str = "recall/store.dnr";
const PAGES: &str = "recall/pages";
const DAY: u64 = 86_400_000;
pub(super) const MAX_BYTES: usize = 32 * 1024 * 1024;
const MAX_PAGES: usize = 2000;
const FILE_LIMIT: usize = 128 * 1024;
const HEADER: &[u8] = b"DNR1";

pub(super) type Secret = Zeroizing<[u8; 32]>;

#[derive(Clone, Deserialize, Serialize, Debug)]
pub(super) struct Preferences {
    pub paused: bool,
    pub days: u64,
    pub excluded: Vec<String>,
}

impl Default for Preferences {
    fn default() -> Self {
        Self {
            paused: false,
            days: 90,
            excluded: vec![],
        }
    }
}

impl Preferences {
    pub fn from(v: &Value) -> io::Result<Self> {
        let mut prefs: Self = serde_json::from_value(v.clone()).map_err(|_| bad("Invalid Recall options"))?;
        if !matches!(prefs.days, 30 | 90 | 365) || prefs.excluded.len() > 200 {
            return Err(bad("Choose 30, 90 or 365 days and at most 200 excluded sites"));
        }
        for item in &mut prefs.excluded {
            let rule = item.trim().to_ascii_lowercase();
            let rule = rule.strip_prefix("www.").unwrap_or(&rule);
            if rule.len() > 253
                || !rule.contains('.')
                || !rule.split('.').all(|label| {
                    (1..=63).contains(&label.len())
                        && !label.starts_with('-')
                        && !label.ends_with('-')
                        && label.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-')
                })
            {
                return Err(bad("Enter site names such as example.org, one per line"));
            }
            *item = rule.to_owned();
        }
        prefs.excluded.sort();
        prefs.excluded.dedup();
        Ok(prefs)
    }

    pub fn address(&self, raw: &str, title: &str) -> Option<String> {
        page_context::may_share(raw, title).ok()?;
        let mut url = page_context::restorable(raw)?;
        let host = url.host_str()?.trim_end_matches('.');
        if self
            .excluded
            .iter()
            .any(|h| host == h || host.strip_suffix(h).is_some_and(|s| s.ends_with('.')))
        {
            return None;
        }
        // Keep hash-router documents separate, but collapse section anchors.
        if !url
            .fragment()
            .is_some_and(|s| s.starts_with('/') || s.starts_with("!/"))
        {
            url.set_fragment(None);
        }
        Some(url.into())
    }

    fn keep(&self, doc: &Document, now: u64) -> bool {
        doc.at <= now.saturating_add(DAY)
            && doc.at >= now.saturating_sub(self.days * DAY)
            && self.address(&doc.url, &doc.title).is_some()
    }
}

fn seal(key: &Secret, slot: &str, id: &str, plain: &[u8]) -> io::Result<Vec<u8>> {
    let cipher = XChaCha20Poly1305::new((&**key).into());
    let mut nonce = [0u8; 24];
    getrandom::fill(&mut nonce).map_err(|_| bad("Recall could not create a nonce"))?;
    let aad = format!("dot-next:recall:v1:{slot}:{id}");
    let payload = Payload {
        msg: plain,
        aad: aad.as_bytes(),
    };
    let data = cipher
        .encrypt(XNonce::from_slice(&nonce), payload)
        .map_err(|_| bad("Recall could not seal a file"))?;
    let mut out = Vec::with_capacity(nonce.len() + data.len());
    out.extend_from_slice(&nonce);
    out.extend_from_slice(&data);
    Ok(out)
}

fn unseal(key: &Secret, slot: &str, id: &str, bytes: &[u8]) -> io::Result<Zeroizing<Vec<u8>>> {
    let rejected = || bad("Recall could not verify this data. No records have been replaced");
    if bytes.len() < 40 {
        return Err(rejected());
    }
    let cipher = XChaCha20Poly1305::new((&**key).into());
    let (nonce, body) = bytes.split_at(24);
    let aad = format!("dot-next:recall:v1:{slot}:{id}");
    cipher
        .decrypt(
            XNonce::from_slice(nonce),
            Payload {
                msg: body,
                aad: aad.as_bytes(),
            },
        )
        .map(Zeroizing::new)
        .map_err(|_| rejected())
}

fn valid_id(id: &str) -> bool {
    id.len() == 32 && id.bytes().all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
}

fn path(id: &str) -> String {
    format!("{PAGES}/{id}.dnr")
}

fn write_settings(store: &Store, slot: &str, secret: &Secret, prefs: &Preferences) -> io::Result<()> {
    let plain = Zeroizing::new(serde_json::to_vec(prefs)?);
    let data = seal(secret, slot, "settings", &plain)?;
    let mut sealed = HEADER.to_vec();
    sealed.extend_from_slice(slot.as_bytes());
    sealed.extend(data);
    store.write_bytes_no_backup(SETTINGS, &sealed)
}

pub(super) fn slot(store: &Store) -> io::Result<Option<String>> {
    let Some(settings) = read_bytes(store, SETTINGS, FILE_LIMIT)? else {
        return Ok(None);
    };
    let name = settings
        .strip_prefix(HEADER)
        .and_then(|b| b.get(..32))
        .and_then(|v| std::str::from_utf8(v).ok())
        .filter(|name| valid_id(name))
        .ok_or_else(|| bad("Recall settings are unreadable. The original file is untouched"))?;
    Ok(Some(name.to_string()))
}

fn names(store: &Store) -> io::Result<Vec<String>> {
    let mut ids = Vec::new();
    let dir = match std::fs::read_dir(store.resolve(PAGES)?) {
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(ids),
        other => other?,
    };
    for file in dir {
        let file = file?;
        if let Some(id) = file
            .file_name()
            .to_str()
            .and_then(|n| n.strip_suffix(".dnr"))
            .filter(|id| valid_id(id))
        {
            if ids.len() > MAX_PAGES + 256 {
                return Err(bad("Too many Recall files to open safely"));
            }
            ids.push(id.to_owned());
        }
    }
    Ok(ids)
}

pub(super) fn clear_pages(store: &Store) -> io::Result<()> {
    for id in names(store)? {
        store.remove(&path(&id))?;
    }
    Ok(())
}

pub(super) struct Archive {
    pub slot: String,
    secret: Secret,
    pub prefs: Preferences,
    pub records: Vec<(Indexed, usize)>,
    pub bytes: usize,
    unavailable: usize,
}

impl Archive {
    pub fn emptied(&mut self) {
        self.bytes = 0;
        self.records.clear();
        self.unavailable = 0;
    }

    pub fn open(store: &Store, name: String, key: Secret, create: bool, now: u64) -> io::Result<Self> {
        if !valid_id(&name) {
            return Err(bad("Invalid Recall key name"));
        }
        let current = slot(store)?;
        let prefs = if create {
            if current.is_some() || !names(store)?.is_empty() {
                return Err(bad("Recall already exists. Unlock the existing collection"));
            }
            let prefs = Preferences::default();
            write_settings(store, &name, &key, &prefs)?;
            prefs
        } else {
            if current.as_deref() != Some(&name) {
                return Err(bad("Recall belongs to a different profile"));
            }
            let bytes = read_bytes(store, SETTINGS, FILE_LIMIT)?.ok_or_else(|| bad("Recall settings are missing"))?;
            let payload = bytes.get(36..).ok_or_else(|| bad("Recall settings are incomplete"))?;
            Preferences::from(&serde_json::from_slice(&unseal(&key, &name, "settings", payload)?)?)?
        };
        let mut archive = Self {
            slot: name,
            secret: key,
            prefs,
            records: vec![],
            bytes: 0,
            unavailable: 0,
        };
        for id in names(store)? {
            let Some(data) = read_bytes(store, &path(&id), FILE_LIMIT)? else {
                continue;
            };
            let record = unseal(&archive.secret, &archive.slot, &id, &data)
                .ok()
                .and_then(|plain| serde_json::from_slice::<Document>(&plain).ok())
                .filter(|doc| {
                    doc.id == id && doc.kind == Kind::Page && doc.title.len() <= 768 && doc.text.len() <= 16_000
                });
            let Some(doc) = record else {
                // Never overwrite or guess at damaged records.
                archive.unavailable += 1;
                archive.bytes += data.len();
                continue;
            };
            if !archive.prefs.keep(&doc, now) {
                store.remove(&path(&id))?;
                continue;
            }
            archive.bytes += data.len();
            archive.records.push((Indexed::new(doc), data.len()));
        }
        archive.trim(store, now)?;
        Ok(archive)
    }

    fn discard(&mut self, store: &Store, index: usize) -> io::Result<()> {
        store.remove(&path(&self.records[index].0.doc.id))?;
        let (_, size) = self.records.swap_remove(index);
        self.bytes -= size;
        Ok(())
    }

    pub fn trim(&mut self, store: &Store, now: u64) -> io::Result<()> {
        let cutoff = now.saturating_sub(self.prefs.days * DAY);
        for i in (0..self.records.len()).rev() {
            if self.records[i].0.doc.at < cutoff {
                self.discard(store, i)?;
            }
        }
        while self.records.len() + self.unavailable > MAX_PAGES || self.bytes > MAX_BYTES {
            let Some((i, _)) = self
                .records
                .iter()
                .enumerate()
                .min_by_key(|(_, record)| record.0.doc.at)
            else {
                return Err(bad("Unreadable records exceed the Recall limit"));
            };
            self.discard(store, i)?;
        }
        Ok(())
    }

    pub fn preferences(&mut self, store: &Store, prefs: Preferences, now: u64) -> io::Result<()> {
        write_settings(store, &self.slot, &self.secret, &prefs)?;
        self.prefs = prefs;
        for i in (0..self.records.len()).rev() {
            if !self.prefs.keep(&self.records[i].0.doc, now) {
                self.discard(store, i)?;
            }
        }
        self.trim(store, now)
    }

    pub fn forget(&mut self, store: &Store, id: &str) -> io::Result<()> {
        let idx = self
            .records
            .iter()
            .position(|row| row.0.doc.id == id)
            .ok_or_else(|| bad("This saved page is no longer available"))?;
        self.discard(store, idx)
    }

    pub fn capture(&mut self, store: &Store, p: &Value, now: u64) -> io::Result<bool> {
        if self.prefs.paused {
            return Ok(false);
        }
        let title = clean(p["title"].as_str().unwrap_or_default(), 768);
        let source = p["url"].as_str().unwrap_or_default();
        let Some(url) = self.prefs.address(source, &title) else {
            return Ok(false);
        };
        let prior = self.records.iter().position(|row| row.0.doc.url == url);
        let Ok(payload) = serde_json::from_str::<Value>(p["capture"].as_str().unwrap_or_default()) else {
            return Ok(false);
        };
        if payload["url"] != source {
            return Ok(false);
        }
        // A page may navigate into a sign-in flow without changing URL. A
        // credential field invalidates an earlier visit even with no article.
        if payload["sensitive"] != false {
            if let Some(i) = prior {
                self.discard(store, i)?;
            }
            return Ok(false);
        }
        let Ok(article) = Article::from_extracted(source, &title, payload) else {
            return Ok(false);
        };
        let (host, text, _) = article.context();
        let text = clean(&text, 16_000);
        if text.chars().count() < 100 {
            return Ok(false);
        }
        let id = prior
            .map(|i| self.records[i].0.doc.id.clone())
            .unwrap_or_else(|| Uuid::new_v4().simple().to_string());
        let title = if title.is_empty() { host.into() } else { title };
        let doc = Document {
            kind: Kind::Page,
            id: id.clone(),
            url,
            title,
            text,
            at: now,
        };
        let plain = Zeroizing::new(serde_json::to_vec(&doc)?);
        let sealed = seal(&self.secret, &self.slot, &id, &plain)?;
        if sealed.len() > FILE_LIMIT {
            return Err(bad("This page is too large for Recall"));
        }
        store.write_bytes_no_backup(&path(&id), &sealed)?;
        if let Some(i) = prior {
            self.bytes -= self.records.swap_remove(i).1;
        }
        self.bytes += sealed.len();
        self.records.push((Indexed::new(doc), sealed.len()));
        self.trim(store, now)?;
        Ok(true)
    }

    pub fn status(&self) -> Value {
        json!({"ok":true,"state":"unlocked","count":self.records.len(),"bytes":self.bytes,
            "unavailable":self.unavailable,"preferences":self.prefs,"limit":MAX_BYTES})
    }
}
