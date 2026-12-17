/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One capture inbox per regular profile, shared by every dashboard. Keep it
//! small enough for a single atomic replace. A deletion has one in-memory undo
//! slot and never leaves a backup copy of the deleted text behind.

use super::{id, invalid, text, valid_id};
use crate::{
    compare::quote,
    notes, page_context,
    storage::{Store, read_bytes},
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use std::time::{Duration, Instant};
use url::Url;

const PATH: &str = "capture-inbox.json";
const MAX_BYTES: usize = 1024 * 1024;
const MAX_ITEMS: usize = 50;
const MAX_TEXT: usize = 12000;

#[derive(Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Kind {
    Note,
    Link,
    Selection,
}

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Item {
    id: String,
    at: u64,
    kind: Kind,
    title: String,
    body: String,
    url: Option<String>,
}

fn message(value: &str) -> bool {
    !value.is_empty()
        && value.encode_utf16().count() <= MAX_TEXT
        && !value.chars().any(|c| {
            (c.is_control() && !matches!(c, '\n' | '\t')) || matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}')
        })
}

fn short(s: &str, limit: usize) -> String {
    let mut label = String::new();
    let mut count = 0;
    for word in s.split_whitespace() {
        if !label.is_empty() {
            label.push(' ');
            count += 1;
        }
        for c in word.chars() {
            count += c.len_utf16();
            if count > limit {
                return label.trim_end().to_owned();
            }
            label.push(c);
        }
    }
    label
}

fn address(raw: &str, title: &str) -> io::Result<String> {
    page_context::may_share(raw, title)?;
    let url = page_context::restorable(raw).ok_or_else(|| invalid("This page can’t be kept in the inbox"))?;
    Ok(url.into())
}

impl Item {
    fn new(p: &Value, native: bool, at: u64) -> io::Result<Self> {
        let mut item = Self {
            id: id(),
            at,
            kind: Kind::Note,
            title: String::new(),
            body: String::new(),
            url: None,
        };
        let raw = p["text"]
            .as_str()
            .unwrap_or("")
            .trim()
            .replace("\r\n", "\n")
            .replace('\r', "\n");
        if !raw.is_empty() && !message(&raw) {
            return Err(invalid("Use up to 12,000 characters of plain text"));
        }
        if native {
            if p["private"] != false {
                return Err(invalid("Use a regular window for the inbox"));
            }
            let title = p["title"].as_str().unwrap_or("");
            if title.len() > 8192 {
                return Err(invalid("Page title is too long"));
            }
            let url = address(p["url"].as_str().unwrap_or(""), title)?;
            item.title = short(title, 180);
            if item.title.is_empty() {
                item.title = Url::parse(&url)
                    .ok()
                    .and_then(|u| u.host_str().map(String::from))
                    .unwrap_or_default();
            }
            item.url = Some(url);
            item.kind = if raw.is_empty() { Kind::Link } else { Kind::Selection };
            item.body = raw;
        } else {
            if raw.is_empty() {
                return Err(invalid("Enter a thought or a web address"));
            }
            // A standalone URL may become an actionable link. Never interpret
            // pasted note content or a forged URL field as navigation.
            if !raw.contains(char::is_whitespace)
                && Url::parse(&raw).is_ok_and(|u| matches!(u.scheme(), "http" | "https"))
            {
                let url = address(&raw, "")?;
                item.kind = Kind::Link;
                item.title = short(&url, 180);
                item.url = Some(url);
            } else {
                item.title = short(raw.lines().next().unwrap_or(""), 100);
                item.body = raw;
            }
        }
        if !item.valid() {
            return Err(invalid("Use plain text or a regular web link"));
        }
        Ok(item)
    }

    fn valid(&self) -> bool {
        valid_id(&self.id)
            && self.at <= 9_007_199_254_740_991
            && text(&self.title, 180)
            && match self.kind {
                Kind::Note => self.url.is_none() && message(&self.body),
                Kind::Link | Kind::Selection => {
                    self.url
                        .as_ref()
                        .is_some_and(|url| address(url, &self.title).is_ok_and(|found| found == *url))
                        && if self.kind == Kind::Link {
                            self.body.is_empty()
                        } else {
                            message(&self.body)
                        }
                }
            }
    }

    fn host(&self) -> Option<String> {
        self.url
            .as_deref()
            .and_then(|s| Url::parse(s).ok())
            .and_then(|u| u.host_str().map(String::from))
    }

    fn preview(&self) -> Value {
        let label = if self.kind == Kind::Selection {
            short(&self.body, 120)
        } else {
            self.title.clone()
        };
        json!({"id":self.id,"at":self.at,"kind":self.kind,"title":label,"host":self.host()})
    }

    fn detail(&self) -> Value {
        let task = if self.body.is_empty() {
            self.title.clone()
        } else {
            short(&self.body, 240)
        };
        json!({"id":self.id,"at":self.at,"kind":self.kind,"title":self.title,"text":self.body,
            "url":self.url,"host":self.host(),"task":task})
    }

    fn note(&self, store: &Store) -> io::Result<Value> {
        let name = self.title.replace(['/', '\\'], " ");
        let title = match name.trim() {
            "" | "." | ".." => "From the inbox",
            s => s,
        };
        let mut markdown = if self.body.is_empty() {
            String::new()
        } else {
            format!("> {}\n\n", quote(&self.body))
        };
        if let Some(url) = &self.url {
            let target = url.replace('(', "%28").replace(')', "%29");
            markdown.push_str(&format!("[{}]({target})", quote(&self.title)));
        }
        let doc = notes::call(store, "create", &json!({"title":title,"markdown":markdown}))?;
        Ok(json!({"ok":true,"id":doc["doc"]["id"]}))
    }
}

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct List {
    version: u8,
    revision: String,
    entries: Vec<Item>,
}

impl List {
    fn read(store: &Store) -> io::Result<Self> {
        let fail = || invalid("Couldn’t open the capture inbox");
        let Some(bytes) = read_bytes(store, PATH, MAX_BYTES)? else {
            return Ok(Self {
                version: 1,
                revision: String::new(),
                entries: vec![],
            });
        };
        let list: Self = serde_json::from_slice(&bytes).map_err(|_| fail())?;
        let mut ids = HashSet::new();
        if list.version != 1
            || !valid_id(&list.revision)
            || list.entries.len() > MAX_ITEMS
            || list.entries.iter().any(|item| !item.valid() || !ids.insert(&item.id))
        {
            return Err(fail());
        }
        Ok(list)
    }

    fn write(&mut self, store: &Store) -> io::Result<()> {
        self.revision = id();
        let data = serde_json::to_vec(self)?;
        if data.len() > MAX_BYTES {
            return Err(invalid("The inbox is full. Remove a capture first."));
        }
        store.write_bytes_no_backup(PATH, &data)
    }

    fn index(&self, p: &Value) -> io::Result<usize> {
        if self.revision != p["inboxRevision"] {
            return Err(invalid("The inbox changed. Choose a capture again."));
        }
        self.entries
            .iter()
            .position(|row| row.id == p["item"])
            .ok_or_else(|| invalid("Capture no longer available"))
    }
}

struct Undo {
    at: Instant,
    revision: String,
    index: usize,
    item: Item,
}

#[derive(Default)]
pub(super) struct Inbox {
    deleted: Option<Undo>,
}

impl Inbox {
    pub(super) fn call(&mut self, store: &Store, method: &str, p: &Value, now: u64) -> io::Result<Value> {
        let mut list = List::read(store)?;
        if self
            .deleted
            .as_ref()
            .is_some_and(|undo| undo.at.elapsed() > Duration::from_secs(120) || undo.revision != list.revision)
        {
            self.deleted = None;
        }
        let mut focus = None;
        let mut duplicate = false;
        match method {
            "capturePage" | "inboxAdd" => {
                let item = Item::new(p, method == "capturePage", now)?;
                if let Some(found) = list
                    .entries
                    .iter()
                    .find(|row| row.url == item.url && row.kind == item.kind && row.body == item.body)
                {
                    focus = Some(found.id.clone());
                    duplicate = true;
                } else {
                    if list.entries.len() >= MAX_ITEMS {
                        return Err(invalid("Keep up to 50 captures. Remove one first."));
                    }
                    focus = Some(item.id.clone());
                    list.entries.insert(0, item);
                    list.write(store)?;
                    self.deleted = None;
                }
            }
            "inboxDelete" => {
                let index = list.index(p)?;
                let item = list.entries.remove(index);
                list.write(store)?;
                self.deleted = Some(Undo {
                    at: Instant::now(),
                    revision: list.revision.clone(),
                    index,
                    item,
                });
            }
            "inboxUndo" => {
                let undo = self
                    .deleted
                    .as_ref()
                    .filter(|undo| undo.revision == p["inboxRevision"])
                    .ok_or_else(|| invalid("Undo is no longer available"))?;
                focus = Some(undo.item.id.clone());
                let index = undo.index.min(list.entries.len());
                let undo = self.deleted.take().unwrap();
                list.entries.insert(index, undo.item);
                if let Err(error) = list.write(store) {
                    self.deleted = Some(Undo {
                        item: list.entries.remove(index),
                        ..undo
                    });
                    return Err(error);
                }
            }
            "inboxNote" => return list.entries[list.index(p)?].note(store),
            "inbox" | "inboxRead" => {}
            _ => return Err(invalid("Unknown inbox control")),
        }
        if method == "capturePage" {
            return Ok(json!({"ok":true,"duplicate":duplicate}));
        }
        let brief = method == "inbox";
        let query = if method == "inboxRead" {
            short(p["query"].as_str().unwrap_or_default(), 100).to_lowercase()
        } else {
            String::new()
        };
        let rows = list
            .entries
            .iter()
            .filter(|row| {
                query.is_empty()
                    || row.title.to_lowercase().contains(&query)
                    || row.body.to_lowercase().contains(&query)
                    || row.url.as_ref().is_some_and(|url| url.to_lowercase().contains(&query))
            })
            .take(if brief { 4 } else { MAX_ITEMS })
            .collect::<Vec<_>>();
        let current = focus.as_deref().or_else(|| p["item"].as_str());
        let selected = rows
            .iter()
            .find(|row| Some(row.id.as_str()) == current)
            .or_else(|| rows.first());
        Ok(
            json!({"ok":true,"revision":list.revision,"total":list.entries.len(),"duplicate":duplicate,
             "items":rows.iter().map(|row|row.preview()).collect::<Vec<_>>(),
             "current":if brief{None}else{selected.map(|row|row.detail())},
             "undo":self.deleted.is_some()}),
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    struct Scratch(Store);
    impl Scratch {
        fn new() -> Self {
            Self(Store::new(std::env::temp_dir().join(format!("epoch-inbox-{}", id()))))
        }
    }
    impl Drop for Scratch {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(self.0.root());
        }
    }
    fn cursor(reply: &Value) -> Value {
        json!({"inboxRevision":reply["revision"],"item":reply["current"]["id"]})
    }
    #[test]
    fn native_capture_checks_the_origin_and_deduplicates_before_writing() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut inbox = Inbox::default();
        for url in [
            "file:///tmp/private",
            "about:notes",
            "https://secret@a.test/page",
            "https://a.test/profile?access_token=secret",
            "https://a.test/login",
            "https://accounts.google.com/",
        ] {
            assert!(
                inbox
                    .call(
                        store,
                        "capturePage",
                        &json!({"url":url,"private":false,"title":"One"}),
                        0
                    )
                    .is_err()
            );
        }
        let mut page = json!({"url":"https://coast.example/guide","title":"A guide","private":true});
        assert!(inbox.call(store, "capturePage", &page, 0).is_err());
        assert!(!store.resolve(PATH).unwrap().exists());
        page["private"] = false.into();
        assert_eq!(
            inbox.call(store, "capturePage", &page, 11).unwrap(),
            json!({"ok":true,"duplicate":false})
        );
        let saved = read_bytes(store, PATH, MAX_BYTES).unwrap().unwrap();
        page["title"] = "A new title".into();
        assert_eq!(inbox.call(store, "capturePage", &page, 20).unwrap()["duplicate"], true);
        assert_eq!(read_bytes(store, PATH, MAX_BYTES).unwrap().unwrap(), saved);
        let cold = Inbox::default().call(store, "inboxRead", &Value::Null, 42).unwrap();
        assert_eq!(cold["total"], 1);
        assert_eq!(cold["current"]["at"], 11);
        assert_eq!(cold["current"]["url"], "https://coast.example/guide");
        assert_eq!(cold["current"]["title"], "A guide");
        let preview = inbox.call(store, "inbox", &Value::Null, 43).unwrap();
        assert!(preview["current"].is_null() && !preview.to_string().contains("/guide"));
    }

    #[test]
    fn selections_are_quoted_and_only_the_chosen_body_can_be_opened() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut inbox = Inbox::default();
        let page = json!({"url":"https://shore.test/bay(3)","title":"North / pier","private":false,"text":"Watch the tide\n![x](https://else.test/tracker)"});
        inbox.call(store, "capturePage", &page, 10).unwrap();
        let long = "🪼".repeat(6200);
        assert!(inbox.call(store, "inboxAdd", &json!({"text":long}), 11).is_err());
        let reply = inbox
            .call(
                store,
                "inboxAdd",
                &json!({"text":"Untitled\nAnother line","url":"https://intruder.test/"}),
                11,
            )
            .unwrap();
        assert!(reply["current"]["url"].is_null());
        let found = inbox.call(store, "inboxRead", &json!({"query":"TIDE"}), 12).unwrap();
        assert_eq!(found["items"].as_array().unwrap().len(), 1);
        assert_eq!(found["current"]["kind"], "selection");
        assert!(!found.to_string().contains("Another line"));
        let note = inbox.call(store, "inboxNote", &cursor(&found), 13).unwrap();
        let doc = notes::call(store, "get", &note).unwrap();
        let markdown = doc["doc"]["markdown"].as_str().unwrap();
        assert!(markdown.starts_with("> Watch the tide\n> !\\[x\\]"));
        assert!(markdown.contains("https://shore.test/bay%283%29"));
        assert!(!markdown.contains("Another line"));
        assert_eq!(inbox.call(store, "inbox", &Value::Null, 14).unwrap()["total"], 2);
    }

    #[test]
    fn stale_tabs_cannot_delete_new_captures_or_replay_an_undo() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut inbox = Inbox::default();
        let old = inbox
            .call(store, "inboxAdd", &json!({"text":"Kept elsewhere"}), 10)
            .unwrap();
        let new = inbox
            .call(store, "inboxAdd", &json!({"text":"Blue horizon"}), 12)
            .unwrap();
        assert!(inbox.call(store, "inboxDelete", &cursor(&old), 13).is_err());
        let removed = inbox.call(store, "inboxDelete", &cursor(&new), 14).unwrap();
        assert_eq!(removed["total"], 1);
        assert_eq!(removed["undo"], true);
        assert!(
            !fs::read_to_string(store.resolve(PATH).unwrap())
                .unwrap()
                .contains("Blue horizon")
        );
        assert_eq!(fs::read_dir(store.root()).unwrap().count(), 1);
        assert_eq!(
            Inbox::default().call(store, "inboxRead", &Value::Null, 14).unwrap()["undo"],
            false
        );
        assert!(inbox.call(store, "inboxUndo", &cursor(&new), 15).is_err());
        let restored = inbox.call(store, "inboxUndo", &cursor(&removed), 16).unwrap();
        assert_eq!(restored["current"]["id"], new["current"]["id"]);
        assert_eq!(restored["total"], 2);
        assert!(inbox.call(store, "inboxUndo", &cursor(&removed), 17).is_err());
        let deleted = inbox.call(store, "inboxDelete", &cursor(&restored), 18).unwrap();
        inbox.deleted.as_mut().unwrap().at = Instant::now() - Duration::from_secs(130);
        assert!(inbox.call(store, "inboxUndo", &cursor(&deleted), 19).is_err());
    }

    #[test]
    fn a_full_or_corrupt_inbox_never_drops_an_earlier_item() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut inbox = Inbox::default();
        let mut list = List {
            version: 1,
            revision: id(),
            entries: vec![],
        };
        for i in 0..MAX_ITEMS {
            list.entries
                .push(Item::new(&json!({"text":format!("Memo {i}")}), false, i as u64).unwrap());
        }
        list.write(store).unwrap();
        let before = fs::read(store.resolve(PATH).unwrap()).unwrap();
        assert!(inbox.call(store, "inboxAdd", &json!({"text":"Too many"}), 51).is_err());
        assert_eq!(fs::read(store.resolve(PATH).unwrap()).unwrap(), before);
        store.write_bytes_no_backup(PATH, b"{corrupt").unwrap();
        assert!(inbox.call(store, "inboxAdd", &json!({"text":"Lost?"}), 55).is_err());
        assert_eq!(fs::read(store.resolve(PATH).unwrap()).unwrap(), b"{corrupt");
    }
}
