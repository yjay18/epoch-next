/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The library is built on a worker only while the native search window is
//! open. Reuse existing records without writing a second copy to the profile.

use super::{
    read_bytes,
    search::{Document, Indexed, Kind, clean},
    vault::Preferences,
};
use crate::storage::Store;
use serde_json::Value;
use std::io;

const BUDGET: usize = 48 * 1024 * 1024;
const MAX_TEXT: usize = 12 * 1024 * 1024;

#[derive(Default)]
pub(super) struct Library {
    pub records: Vec<Indexed>,
    pub partial: bool,
    total: usize,
    used: usize,
}

fn document(store: &Store, relative: &str, max: usize, total: &mut usize) -> Option<Value> {
    let bytes = read_bytes(store, relative, max).ok()??;
    *total += bytes.len();
    serde_json::from_slice(&bytes).ok()
}

fn words(v: &Value, key: &str) -> String {
    v[key].as_str().map_or_else(String::new, |s| clean(s, 16_000))
}

fn extract(kind: Kind, id: &str, v: &Value) -> Option<Document> {
    if v["id"] != id || !v["deletedAt"].is_null() {
        return None;
    }
    let mut title = words(v, "title");
    let at = v["at"].as_u64().or_else(|| v["updatedAt"].as_u64()).unwrap_or_default();
    let mut text = String::new();
    let mut add = |token: &str| {
        if text.len() >= 16_000 {
            return;
        }
        if !text.is_empty() {
            text.push(' ');
        }
        text.push_str(&clean(token, 16_000 - text.len()));
    };
    match kind {
        Kind::Reading => {
            for block in v["blocks"].as_array()?.iter().take(4096) {
                add(block["text"].as_str().unwrap_or_default());
            }
        }
        Kind::Note => add(v["markdown"].as_str()?),
        Kind::Chat => {
            for turn in v["turns"].as_array()?.iter().rev().take(100) {
                add(turn["question"].as_str().unwrap_or_default());
                add(turn["answer"].as_str().unwrap_or_default());
            }
        }
        Kind::Drawing => {
            if title.is_empty() {
                title = words(v, "name");
            }
            for el in v["scene"]["elements"].as_array()?.iter().take(4096) {
                if el["type"] == "text" {
                    add(el["text"].as_str().unwrap_or_default());
                }
                if let Some(label) = el["card"]["title"].as_str() {
                    add(label);
                }
            }
        }
        Kind::Space => {
            title = words(v, "name");
            for tab in v["pages"]["tabs"].as_array()?.iter().take(128) {
                add(tab["title"].as_str().unwrap_or_default());
            }
        }
        _ => return None,
    }
    if title.is_empty() {
        title = if kind == Kind::Drawing {
            "Untitled drawing".into()
        } else {
            "Untitled".into()
        };
    }
    Some(Document {
        kind,
        id: id.into(),
        url: String::new(),
        title,
        text,
        at,
    })
}

impl Library {
    fn insert(&mut self, doc: Document) {
        self.used += doc.text.len() + doc.title.len();
        self.records.push(Indexed::new(doc));
    }

    fn folder(&mut self, store: &Store, folder: &str, kind: Kind, limit: usize, maximum: usize) -> io::Result<()> {
        let dir = match std::fs::read_dir(store.resolve(folder)?) {
            Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(()),
            other => other?,
        };
        let mut files = Vec::new();
        let size = if matches!(kind, Kind::Note | Kind::Drawing) {
            16
        } else {
            32
        };
        for entry in dir {
            let item = entry?;
            let file = item.file_name();
            let Some(name) = file.to_str() else { continue };
            let Some(id) = name
                .strip_suffix(".json")
                .filter(|id| id.len() == size && id.bytes().all(|c| c.is_ascii_hexdigit()))
            else {
                continue;
            };
            if files.len() >= 4096 {
                self.partial = true;
                break;
            }
            if item.file_type()?.is_file() {
                files.push((item.metadata()?.modified().ok(), id.to_string()));
            }
        }
        files.sort_unstable_by_key(|a| std::cmp::Reverse(a.0));
        if files.len() > limit {
            self.partial = true;
        }
        for (_, id) in files.into_iter().take(limit) {
            if self.total >= BUDGET || self.used >= MAX_TEXT {
                self.partial = true;
                break;
            }
            if let Some(v) = document(store, &format!("{folder}/{id}.json"), maximum, &mut self.total) {
                if let Some(doc) = extract(kind, &id, &v) {
                    self.insert(doc);
                }
            } else {
                self.partial = true;
            }
        }
        Ok(())
    }

    pub fn load(store: &Store, input: &Value, prefs: &Preferences) -> Self {
        let mut library = Self::default();
        for (src, kind, cap) in [("tabs", Kind::Tab, 512), ("history", Kind::History, 1500)] {
            if let Some(entries) = input[src].as_array() {
                for row in entries.iter().take(cap) {
                    let title = clean(row["title"].as_str().unwrap_or_default(), 768);
                    let Some(raw) = row["url"].as_str() else { continue };
                    if prefs.address(raw, &title).is_none() {
                        continue;
                    }
                    let id = if kind == Kind::Tab {
                        row["id"].as_u64().unwrap_or_default().to_string()
                    } else {
                        String::new()
                    };
                    let at = row["at"].as_u64().unwrap_or_default();
                    let host = crate::page_context::restorable(raw)
                        .and_then(|u| u.host_str().map(str::to_owned))
                        .unwrap_or_default();
                    library.insert(Document {
                        kind,
                        id,
                        title: if title.is_empty() { host.clone() } else { title },
                        url: raw.into(),
                        text: host,
                        at,
                    });
                }
            }
        }
        if let Some(v) = document(store, "spaces.json", 2 * 1024 * 1024, &mut library.total)
            && let Some(entries) = v["spaces"].as_array()
        {
            for entry in entries.iter().take(32) {
                if let Some(id) = entry["id"]
                    .as_str()
                    .filter(|id| id.len() == 32 && id.bytes().all(|c| c.is_ascii_hexdigit()))
                    && let Some(doc) = extract(Kind::Space, id, entry)
                {
                    library.insert(doc);
                }
            }
        }
        for (folder, kind, limit, size) in [
            ("reading", Kind::Reading, 200, 256 * 1024),
            ("docs", Kind::Note, 512, 2 * 1024 * 1024),
            ("chat/threads", Kind::Chat, 100, 384 * 1024),
            ("docs/drawings", Kind::Drawing, 128, 4 * 1024 * 1024),
        ] {
            if kind == Kind::Chat && input["chat"] != true {
                continue;
            }
            if library.folder(store, folder, kind, limit, size).is_err() {
                library.partial = true;
            }
        }
        library
    }
}
