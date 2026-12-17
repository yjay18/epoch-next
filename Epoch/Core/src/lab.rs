/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local, per-profile Files and Lab. Only the native file chooser can supply
//! an import or export path. Analysis is bounded data processing in Rust.
mod analysis;
mod files;
mod pins;
mod table;
#[cfg(test)]
mod tests;
mod worker;

use crate::dashboard::{Dashboards, valid_id};
use crate::storage::Store;
use base64::{Engine as _, engine::general_purpose::STANDARD};
use files::{Catalog, Entry};
use serde_json::{Value, json};
use std::io;
use std::path::Path;
use std::sync::{Arc, Mutex};
use std::time::{SystemTime, UNIX_EPOCH};
use table::Table;
use uuid::Uuid;
pub(super) use worker::Service;

type Boards = Arc<Mutex<Dashboards>>;

fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}
fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
fn bad(message: &str) -> io::Error {
    io::Error::other(message)
}
fn invalid() -> io::Error {
    bad("Reopen Files and try again.")
}
fn required<'a>(p: &'a Value, key: &str) -> io::Result<&'a str> {
    p[key].as_str().ok_or_else(invalid)
}

struct Dataset {
    id: String,
    rev: String,
    table: Table,
}
struct Engine {
    store: Store,
    boards: Boards,
    cached: Option<Dataset>,
}

const SAMPLE: &str = "Month,Station,Trips,Distance (km),Hours\n\
Jan,Harbour,42,270,55\nFeb,Harbour,48,285,58\nMar,Harbour,78,415,86\nApr,Harbour,81,485,93\nMay,Harbour,92,561,111\nJun,Harbour,118,680,148\n\
Jan,North pier,27,118,31\nFeb,North pier,32,144,36\nMar,North pier,48,253,59\nApr,North pier,51,290,64\nMay,North pier,68,351,79\nJun,North pier,83,417,97\n\
Jan,Dunes,17,137,28\nFeb,Dunes,23,162,32\nMar,Dunes,25,197,36\nApr,Dunes,54,428,95\nMay,Dunes,62,545,114\nJun,Dunes,69,606,127\n";

fn export(store: &Store, entry: &Entry, data: &Value) -> io::Result<Value> {
    let error = || bad("Choose a destination outside the profile with the original file type.");
    let path = Path::new(required(data, "destination")?);
    let name = path.file_name().and_then(|v| v.to_str()).ok_or_else(error)?;
    let parent = path.parent().filter(|d| d.is_dir()).ok_or_else(error)?;
    let ext = Path::new(&entry.name).extension().ok_or_else(error)?;
    if !path.is_absolute()
        || entry.trashed
        || !path.extension().is_some_and(|s| s.eq_ignore_ascii_case(ext))
        || parent
            .canonicalize()
            .map_err(|_| error())?
            .starts_with(store.root().canonicalize().map_err(|_| error())?)
    {
        return Err(error());
    }
    let bytes = entry.bytes(store)?;
    Store::new(parent)
        .write_bytes_no_backup(name, &bytes)
        .map_err(|_| bad("Couldn’t export the file. Choose a different destination."))?;
    Ok(json!({"ok":true,"saved":true}))
}

impl Engine {
    fn new(store: Store, boards: Boards) -> Self {
        Self {
            store,
            boards,
            cached: None,
        }
    }
    fn table(&mut self, entry: &Entry, source: Option<&str>) -> io::Result<&Table> {
        if entry.trashed || entry.is_image() {
            return Err(invalid());
        }
        if self
            .cached
            .as_ref()
            .is_none_or(|c| c.id != entry.id || c.rev != entry.rev)
        {
            self.cached = None;
            let bytes;
            let text = if let Some(source) = source {
                source
            } else {
                bytes = entry.bytes(&self.store)?;
                std::str::from_utf8(&bytes).map_err(|_| invalid())?
            };
            let table = Table::parse(entry.format(), text)?;
            self.cached = Some(Dataset {
                id: entry.id.clone(),
                rev: entry.rev.clone(),
                table,
            });
        }
        Ok(&self.cached.as_ref().ok_or_else(invalid)?.table)
    }
    fn open(&mut self, entry: &Entry, task: &str) -> io::Result<Value> {
        if entry.trashed {
            return Err(bad("Restore this file before opening it."));
        }
        let mut reply = json!({"ok":true,"file":entry.summary(),"pins":entry.pins.iter().map(|pin|pin.view(entry,true)).collect::<Vec<_>>()});
        let bytes = entry.bytes(&self.store)?;
        if entry.is_image() {
            let format = match entry.format() {
                "jpg" => "jpeg",
                other => other,
            };
            reply["image"] = json!(format!("data:image/{format};base64,{}", STANDARD.encode(bytes)));
        } else {
            let raw = std::str::from_utf8(&bytes).map_err(|_| invalid())?;
            if matches!(entry.format(), "csv" | "tsv" | "json") {
                match self.table(entry, Some(raw)) {
                    Ok(table) => {
                        let suggestion = table.suggestion(task);
                        reply["schema"] = table.schema();
                        reply["analysis"] = table.query(&suggestion)?;
                        reply["advice"] = suggestion["advice"].clone();
                    }
                    Err(e) => reply["issue"] = json!(e.to_string()),
                }
            }
            // Large tables cross the bridge as one page. An explicit editor
            // request reads the whole original, including BOM and newlines.
            if reply["schema"].is_null() || raw.len() <= 48 * 1024 {
                reply["text"] = json!(raw);
            }
        }
        Ok(reply)
    }
    fn placements(&self) -> io::Result<Value> {
        self.boards
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .insight_boards(&self.store)
    }

    fn call(&mut self, method: &str, data: &Value) -> io::Result<Value> {
        if method == "boards" {
            return self.placements();
        }
        let catalog = if matches!(
            method,
            "open" | "read" | "query" | "calculate" | "row" | "exportInfo" | "export" | "unpin"
        ) {
            Catalog::single(&self.store, required(data, "id")?)?
        } else {
            Catalog::read(&self.store)?
        };
        let mut warning = None;
        let item = match method {
            "list" => return Ok(catalog.list()),
            "insights" => return catalog.insights(required(data, "board")?),
            "open" => {
                let entry = catalog.find(required(data, "id")?)?;
                if data.get("rev").is_some() {
                    entry.check(data)?;
                }
                let task = data["task"].as_str().unwrap_or_default();
                if task.len() > 1024 {
                    return Err(invalid());
                }
                return self.open(entry, task);
            }
            "read" => {
                let item = catalog.get(data)?;
                if item.trashed || item.is_image() {
                    return Err(invalid());
                }
                let bytes = item.bytes(&self.store)?;
                return Ok(json!({"ok":true,"text":std::str::from_utf8(&bytes).map_err(|_|invalid())?}));
            }
            "query" | "calculate" => {
                let item = catalog.get(data)?;
                let table = self.table(item, None)?;
                if method == "query" {
                    return table.query(data);
                }
                let task = required(data, "task")?;
                if task.len() > 1024 {
                    return Err(invalid());
                }
                let suggestion = table.suggestion(task);
                let mut answer = table.query(&suggestion)?;
                answer["advice"] = suggestion["advice"].clone();
                return Ok(answer);
            }
            "row" => {
                let table = self.table(catalog.get(data)?, None)?;
                let index = data["index"]
                    .as_u64()
                    .and_then(|v| v.checked_sub(1))
                    .ok_or_else(invalid)?;
                let row = table.rows.get(index as usize).ok_or_else(invalid)?;
                return Ok(json!({"ok":true,"cells":row}));
            }
            "exportInfo" => {
                let entry = catalog.get(data)?;
                if entry.trashed {
                    return Err(invalid());
                }
                return Ok(json!({"ok":true,"name":entry.name}));
            }
            "export" => return export(&self.store, catalog.get(data)?, data),
            "import" => Some(catalog.import(&self.store, data)?),
            "sample" => Some(catalog.create(&self.store, "Coastal trips.csv", data, SAMPLE.as_bytes().to_vec())?),
            "create" => Some(catalog.create(
                &self.store,
                required(data, "name")?,
                data,
                required(data, "text")?.as_bytes().to_vec(),
            )?),
            "save" | "rename" | "trash" | "restore" | "erase" => catalog.change(&self.store, method, data)?,
            "unpin" => Some(catalog.unpin(&self.store, data)?),
            "pin" => {
                let target = required(data, "board")?;
                let list = self.placements()?;
                if !list["boards"].as_array().is_some_and(|rows| {
                    rows.iter()
                        .any(|b| b["id"] == target && b["revision"] == data["boardRev"])
                }) {
                    return Err(bad("This dashboard changed. Reopen Pin to dashboard and try again."));
                }
                let store = self.store.clone();
                let table = self.table(catalog.get(data)?, None)?;
                let saved = catalog.pin(&store, data, table)?;
                // A concurrent board edit must never be overwritten by a chart.
                // Its definition remains available with the source in Files.
                if self
                    .boards
                    .lock()
                    .unwrap_or_else(|e| e.into_inner())
                    .place_insights(&store, target, required(data, "boardRev")?, now())
                    .is_err()
                {
                    warning = Some(
                        "The chart was saved with your file. Add Data charts in Edit layout or choose a different dashboard.",
                    );
                }
                Some(saved)
            }
            _ => return Err(invalid()),
        };
        if let Some(cache) = &mut self.cached
            && (data["id"] == cache.id || item.as_ref().is_some_and(|e| e.id == cache.id))
        {
            if let Some(updated) = item.as_ref()
                && matches!(method, "pin" | "unpin")
                && data["rev"] == cache.rev
            {
                // These operations only replace the header. Reuse its parsed table.
                cache.rev.clone_from(&updated.rev);
            } else {
                self.cached = None;
            }
        }
        Ok(
            json!({"ok":true,"changed":true,"file":item.as_ref().map(Entry::summary),"warning":warning,
            "board":if method=="pin"{data["board"].as_str()}else{None}}),
        )
    }
}
