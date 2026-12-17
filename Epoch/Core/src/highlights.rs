/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! On-page highlights are part of browsing history. Offline Reader annotations
//! have their own lifetime. Only fingerprints cross visits, even on import.
mod fingerprint;
#[cfg(test)]
#[path = "../../Extractor/src/locator.rs"]
mod locator;
#[cfg(test)]
mod tests;

use crate::{
    page_context,
    storage::{self, Store},
};
use fingerprint::{Fingerprint, PER_PAGE, digest, normalize};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{BTreeMap, HashSet};
use std::io;
use url::Url;
use uuid::Uuid;

const FILE: &str = "page-highlights.json";
const MAX_FILE: usize = 4 * 1024 * 1024;
const MAX_TOTAL: usize = 5000;

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Saved {
    id: String,
    at: i64,
    anchor: Fingerprint,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Page {
    sites: Vec<String>,
    marks: Vec<Saved>,
}

#[derive(Clone, Default, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Index {
    pages: BTreeMap<String, Page>,
}

#[derive(Default)]
pub(crate) struct Highlights {
    index: Option<Index>,
}

fn invalid() -> io::Error {
    io::Error::other("Choose a passage on an ordinary web page")
}

fn address(p: &Value) -> io::Result<Url> {
    let source = p["url"].as_str().ok_or_else(invalid)?;
    page_context::may_share(source, p["title"].as_str().unwrap_or_default())?;
    canonical(source)
}

fn canonical(source: &str) -> io::Result<Url> {
    let mut url = page_context::restorable(source).ok_or_else(invalid)?;
    // A heading or text directive can change without altering the article.
    // Hash routers, on the other hand, can show different pages.
    if !url
        .fragment()
        .is_some_and(|s| s.starts_with('/') || s.starts_with("!/"))
    {
        url.set_fragment(None);
    }
    Ok(url)
}

fn site_id(host: &str) -> String {
    digest(host.trim_end_matches('.').to_ascii_lowercase().as_str())[..32].to_owned()
}

fn sites(url: &Url) -> Vec<String> {
    // When the user forgets a site, Ladybird supplies the registrable domain.
    // Index every host suffix for that exact comparison without needing a
    // second copy of the public suffix list in the importer.
    let mut host = url.host_str().unwrap_or_default().trim_end_matches('.');
    let mut out = vec![site_id(host)];
    if url.domain().is_some() {
        while let Some((_, rest)) = host.split_once('.') {
            out.push(site_id(rest));
            host = rest;
        }
    }
    out
}

fn valid_key(s: &str, len: usize) -> bool {
    s.len() == len && s.bytes().all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase())
}

impl Index {
    fn check(&self) -> io::Result<()> {
        let mut ids = HashSet::new();
        for (hash, page) in &self.pages {
            if !valid_key(hash, 64)
                || page.sites.is_empty()
                || page.sites.len() > 128
                || page.sites.iter().any(|key| !valid_key(key, 32))
                || page.marks.is_empty()
                || page.marks.len() > PER_PAGE
                || page
                    .marks
                    .iter()
                    .any(|m| !valid_key(&m.id, 32) || m.at <= 0 || !m.anchor.valid() || !ids.insert(&m.id))
                || ids.len() > MAX_TOTAL
            {
                return Err(io::Error::other("Unable to read saved highlights"));
            }
        }
        Ok(())
    }

    fn count(&self) -> usize {
        self.pages.values().map(|p| p.marks.len()).sum()
    }

    fn insert(&mut self, data: &Imported) -> io::Result<bool> {
        let page = self.pages.entry(data.key.clone()).or_insert_with(|| Page {
            sites: data.sites.clone(),
            marks: Vec::new(),
        });
        if page.marks.iter().any(|m| m.anchor == data.saved.anchor) {
            return Ok(false);
        }
        if page.marks.len() == PER_PAGE {
            return Err(io::Error::other("This page already has 32 highlights"));
        }
        page.marks.push(data.saved.clone());
        Ok(true)
    }
}

pub(crate) struct Imported {
    key: String,
    sites: Vec<String>,
    saved: Saved,
}

impl Imported {
    fn new(url: &Url, at: i64, anchor: Fingerprint) -> Self {
        Self {
            key: digest(url.as_str()),
            sites: sites(url),
            saved: Saved {
                id: Uuid::new_v4().simple().to_string(),
                at,
                anchor,
            },
        }
    }
}

pub(crate) fn electron(p: &Value) -> Option<Imported> {
    let url = address(p).ok()?;
    let at = p["at"].as_i64().filter(|v| *v > 0)?;
    let quote = normalize(p["quote"].as_str()?)?;
    let before = p["prefix"].as_str().filter(|s| s.chars().count() <= 40)?;
    let after = p["suffix"].as_str().filter(|s| s.chars().count() <= 40)?;
    Some(Imported::new(&url, at, Fingerprint::from_parts(before, &quote, after)))
}

impl Highlights {
    // Hot path on normal visits. With an empty library there is no parsing,
    // allocation, renderer call, timer or disk access after the first lookup.
    pub(crate) fn contains(&mut self, store: &Store, address: &str) -> bool {
        let Ok(index) = self.load(store) else { return false };
        !index.pages.is_empty() && canonical(address).is_ok_and(|url| index.pages.contains_key(&digest(url.as_str())))
    }

    fn load(&mut self, store: &Store) -> io::Result<&Index> {
        if self.index.is_none() {
            let index: Index = match storage::read_bytes(store, FILE, MAX_FILE)? {
                Some(bytes) => serde_json::from_slice(&bytes)?,
                None => Index::default(),
            };
            index.check()?;
            self.index = Some(index);
        }
        Ok(self.index.as_ref().unwrap())
    }

    fn save(&mut self, store: &Store, next: Index) -> io::Result<()> {
        if next.pages.is_empty() {
            store.remove(FILE)?;
        } else {
            next.check()?;
            let bytes = serde_json::to_vec(&next)?;
            if bytes.len() > MAX_FILE {
                return Err(io::Error::other("Highlights storage is full"));
            }
            store.write_bytes_no_backup(FILE, &bytes)?;
        }
        self.index = Some(next);
        Ok(())
    }

    pub(crate) fn import(&mut self, store: &Store, entries: &[Imported]) -> io::Result<usize> {
        let mut next = self.load(store)?.clone();
        let limit = MAX_TOTAL.saturating_sub(next.count());
        let mut added = 0;
        for data in entries {
            if added == limit {
                break;
            }
            if next.insert(data).unwrap_or(false) {
                added += 1;
            }
        }
        if added > 0 {
            self.save(store, next)?;
        }
        Ok(added)
    }

    fn call(&mut self, store: &Store, action: &str, p: &Value) -> io::Result<Value> {
        if p["private"] != false {
            return Err(invalid());
        }
        let done = json!({"ok":true});
        if action == "since" && p["since"].as_i64().is_some_and(|s| s <= 0) {
            // Clear even an unreadable old index.
            self.save(store, Index::default())?;
            return Ok(done);
        }
        let index = self.load(store)?;
        if action == "since" || action == "site" {
            if index.pages.is_empty() {
                return Ok(done);
            }
            let mut next = index.clone();
            if action == "since" {
                let since = p["since"].as_i64().ok_or_else(invalid)?;
                for page in next.pages.values_mut() {
                    page.marks.retain(|m| m.at < since);
                }
                next.pages.retain(|_, page| !page.marks.is_empty());
            } else {
                let site = site_id(p["site"].as_str().ok_or_else(invalid)?);
                next.pages.retain(|_, page| !page.sites.contains(&site));
            }
            if next.count() != index.count() {
                self.save(store, next)?;
            }
            return Ok(done);
        }
        if action == "plan" && index.pages.is_empty() {
            return Ok(json!({"ok":true,"marks":[]}));
        }
        let url = address(p)?;
        let key = digest(url.as_str());
        if action == "plan" {
            let list = index
                .pages
                .get(&key)
                .into_iter()
                .flat_map(|page| &page.marks)
                .map(|m| json!({"id":m.id,"anchor":m.anchor}))
                .collect::<Vec<_>>();
            return Ok(json!({"ok":true,"marks":list}));
        }
        if action == "add" {
            let quote = p["quote"]
                .as_str()
                .filter(|s| s.len() <= 8192)
                .and_then(normalize)
                .ok_or_else(invalid)?;
            let anchor: Fingerprint = serde_json::from_value(p["anchor"].clone()).map_err(|_| invalid())?;
            if !anchor.valid() || !anchor.matches(&quote) {
                return Err(io::Error::other("The selection changed. Select those words again."));
            }
            let mut next = index.clone();
            let entry = Imported::new(&url, jiff::Timestamp::now().as_millisecond(), anchor);
            if !next.insert(&entry)? {
                return Ok(json!({"ok":true,"duplicate":true}));
            }
            if index.count() >= MAX_TOTAL {
                return Err(io::Error::other("Remove an older highlight before adding another"));
            }
            self.save(store, next)?;
            return Ok(json!({"ok":true,"id":entry.saved.id}));
        }
        if action == "remove" || action == "page" {
            if !index.pages.contains_key(&key) {
                return Ok(done);
            }
            let mut next = index.clone();
            if action == "remove" {
                let id = p["id"].as_str().ok_or_else(invalid)?;
                let page = next.pages.get_mut(&key).unwrap();
                page.marks.retain(|m| m.id != id);
                if page.marks.is_empty() {
                    next.pages.remove(&key);
                }
                if next.count() == index.count() {
                    return Err(io::Error::other("That highlight changed"));
                }
            } else {
                next.pages.remove(&key);
            }
            self.save(store, next)?;
            return Ok(done);
        }
        Err(invalid())
    }

    pub(crate) fn handle(&mut self, store: &Store, action: &str, data: &str) -> String {
        let payload = (data.len() <= 32 * 1024)
            .then(|| serde_json::from_str::<Value>(data).ok())
            .flatten();
        payload
            .as_ref()
            .ok_or_else(invalid)
            .and_then(|p| self.call(store, action, p))
            .unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
            .to_string()
    }
}
