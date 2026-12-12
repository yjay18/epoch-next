/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Native-only local search. No renderer has a handle to this service. The
//! worker owns the decrypted collection and handles disk I/O, ranking and
//! encryption serially. An unopened collection requires no thread or I/O.

mod library;
mod search;
mod vault;
mod worker;

pub(crate) use worker::Service;

use crate::storage::Store;
use library::Library;
use search::Kind;
use serde_json::{Value, json};
use std::io::{self, Read};
use std::time::{SystemTime, UNIX_EPOCH};
use uuid::Uuid;
use vault::{Archive, Preferences, Secret};

fn bad(message: &str) -> io::Error {
    io::Error::other(message)
}
fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

fn read_bytes(store: &Store, relative: &str, max: usize) -> io::Result<Option<Vec<u8>>> {
    let path = store.resolve(relative)?;
    let mut options = std::fs::File::options();
    options.read(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    let file = match options.open(path) {
        Ok(f) => f,
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(e),
    };
    let meta = file.metadata()?;
    if !meta.is_file() || meta.len() > max as u64 {
        return Err(bad("Recall file is too large or unreadable"));
    }
    let mut bytes = Vec::with_capacity(meta.len() as usize);
    file.take(max as u64 + 1).read_to_end(&mut bytes)?;
    if bytes.len() > max {
        return Err(bad("Recall file changed while reading"));
    }
    Ok(Some(bytes))
}

struct Engine {
    store: Store,
    owner: u64,
    library: Library,
    archive: Option<Archive>,
    candidate: String,
    generation: u64,
    last_error: Option<String>,
}

impl Engine {
    fn new(store: Store) -> Self {
        Self {
            store,
            owner: 0,
            library: Library::default(),
            archive: None,
            candidate: Uuid::new_v4().simple().to_string(),
            generation: 1,
            last_error: None,
        }
    }

    fn status(&self) -> Value {
        let mut state = if let Some(archive) = &self.archive {
            archive.status()
        } else {
            match vault::slot(&self.store) {
                Ok(Some(slot)) => json!({"ok":true,"state":"locked","slot":slot}),
                Ok(None) => json!({"ok":true,"state":"off","slot":self.candidate}),
                // Damage to an optional archive must not block local tab
                // or note search, or offer to replace a recoverable key.
                Err(_) => {
                    json!({"ok":true,"state":"unavailable","error":"Archive settings are unreadable. The original files have been kept."})
                }
            }
        };
        state["partial"] = json!(self.library.partial);
        if self.last_error.is_some() {
            state["error"] = json!(self.last_error);
        }
        state
    }

    fn unlock(&mut self, slot: String, key: Secret, create: bool) -> io::Result<Value> {
        if self.owner == 0 || self.archive.is_some() || (create && slot != self.candidate) {
            return Err(bad("Reopen Recall and try again"));
        }
        let archive = Archive::open(&self.store, slot, key, create, now())?;
        self.archive = Some(archive);
        self.generation += 1;
        self.last_error = None;
        Ok(self.status())
    }

    fn active(&mut self) -> io::Result<&mut Archive> {
        self.archive.as_mut().ok_or_else(|| bad("Unlock Recall first"))
    }

    fn search(&mut self, p: &Value, at: u64) -> io::Result<Value> {
        let term = p["text"]
            .as_str()
            .filter(|s| s.chars().count() <= 200)
            .ok_or_else(|| bad("Search up to 200 characters"))?;
        let filter = if p["kind"].is_null() {
            None
        } else {
            Some(serde_json::from_value::<Kind>(p["kind"].clone())?)
        };
        if let Some(a) = self.archive.as_mut() {
            a.trim(&self.store, at)?;
        }
        let stored = self
            .archive
            .iter()
            .flat_map(|archive| archive.records.iter().map(|(row, _)| row));
        let local = self.library.records.iter().filter(|entry| {
            if entry.doc.kind == Kind::Chat && p["chat"] != true {
                return false;
            }
            if matches!(entry.doc.kind, Kind::Tab | Kind::History)
                && let Some(a) = &self.archive
                && !a.prefs.excluded.is_empty()
            {
                return a.prefs.address(&entry.doc.url, &entry.doc.title).is_some();
            }
            true
        });
        let rows = search::rank(local.chain(stored), term, filter, 40);
        Ok(json!({"ok":true,"items":rows,"partial":self.library.partial}))
    }

    fn call(&mut self, p: Value) -> io::Result<Value> {
        let owner = p["owner"].as_u64().unwrap_or_default();
        let method = p["op"].as_str().ok_or_else(|| bad("Unknown Recall action"))?;
        let at = now();
        if method == "capture" {
            if p["generation"] != self.generation {
                return Ok(json!({"ok":false}));
            }
            let store = self.store.clone();
            let saved = self.active()?.capture(&store, &p, at)?;
            return Ok(json!({"ok":true,"saved":saved}));
        }
        if owner == 0 || (method != "open" && owner != self.owner) {
            return Err(bad("Reopen Recall and try again"));
        }
        let store = self.store.clone();
        match method {
            "open" => {
                self.owner = owner;
                let default = Preferences::default();
                let prefs = self.archive.as_ref().map_or(&default, |a| &a.prefs);
                self.library = Library::load(&store, &p, prefs);
                if let Some(a) = self.archive.as_mut() {
                    a.trim(&store, at)?;
                }
            }
            "close" => {
                self.library = Library::default();
                self.owner = 0;
                return Ok(json!({"ok":true}));
            }
            "query" => return self.search(&p, at),
            "settings" => {
                let prefs = Preferences::from(&p["settings"])?;
                self.generation += 1;
                self.active()?.preferences(&store, prefs, at)?;
            }
            "lock" => {
                self.archive = None;
                self.generation += 1;
            }
            "forget" => {
                self.generation += 1;
                self.active()?.forget(&store, p["id"].as_str().unwrap_or_default())?;
            }
            "clear" if p["confirm"] == true => {
                self.generation += 1;
                vault::clear_pages(&store)?;
                if let Some(a) = self.archive.as_mut() {
                    a.emptied();
                }
                self.last_error = None;
            }
            _ => return Err(bad("Unknown Recall action")),
        }
        Ok(self.status())
    }
}

#[cfg(test)]
mod tests;
