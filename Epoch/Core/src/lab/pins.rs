/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Charts live with their source. A save either replaces values, labels and
//! chart snapshots in one rename or keeps the old file. A missing column or
//! a change of units preserves the last good chart and marks it as stale.
use super::analysis::{Recipe, ResultSet};
use super::files::{Catalog, Entry, clean};
use super::table::Table;
use super::{Store, Value, bad, id, io, json, now, valid_id};
use serde::{Deserialize, Serialize};
use std::collections::HashSet;

const PER_BOARD: usize = 6;
const PER_FILE: usize = 4;
const MAX_PINS: usize = 32;

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Pin {
    pub id: String,
    pub board: String,
    label: String,
    recipe: Recipe,
    stats: ResultSet,
    updated: u64,
    stale: bool,
}

fn board_id(s: &str) -> bool {
    valid_id(s) || matches!(s, "work" | "personal" | "studio")
}

impl Pin {
    pub fn view(&self, source: &Entry, editor: bool) -> Value {
        let mut result = json!({"id":self.id,"board":self.board,"label":self.label,"file":source.id,"rev":source.rev,
            "name":source.name,"stats":self.stats,"updated":self.updated,"stale":self.stale,"line":self.recipe.line,
            "title":self.recipe.title(),"filtered":!self.recipe.filter.is_empty(),"plot":self.stats.plot()});
        if editor {
            result["recipe"] = json!(self.recipe);
        }
        result
    }
    fn valid(&self) -> bool {
        valid_id(&self.id)
            && board_id(&self.board)
            && clean(&self.label, 64)
            && self.stats.valid()
            && self.recipe.valid()
            && self.updated <= 8_640_000_000_000_000
    }

    fn refresh(&mut self, table: Option<&Table>) {
        let Some(next) = table
            .and_then(|table| table.aggregate(&self.recipe).ok())
            .filter(|v| v.units == self.stats.units && v.total.is_some() && v.matches > 0)
        else {
            self.stale = true;
            return;
        };
        self.stats = next;
        self.updated = now();
        self.stale = false;
    }
}

pub(super) fn valid(pins: &[Pin]) -> bool {
    let mut keys = HashSet::new();
    pins.len() <= PER_FILE && pins.iter().all(|p| keys.insert(&p.id) && p.valid())
}

pub(super) fn update(entry: &mut Entry, bytes: &[u8]) {
    if entry.pins.is_empty() {
        return;
    }
    let table = std::str::from_utf8(bytes)
        .ok()
        .and_then(|s| Table::parse(entry.format(), s).ok());
    for pin in &mut entry.pins {
        pin.refresh(table.as_ref());
    }
}

impl Catalog {
    pub fn insights(&self, key: &str) -> io::Result<Value> {
        if !board_id(key) {
            return Err(bad("Choose a dashboard."));
        }
        let mut pins: Vec<_> = self
            .items
            .iter()
            .filter(|entry| !entry.trashed)
            .flat_map(|entry| {
                entry
                    .pins
                    .iter()
                    .filter(|pin| pin.board == key)
                    .map(|p| p.view(entry, false))
            })
            .take(PER_BOARD)
            .collect();
        pins.sort_by_key(|v| std::cmp::Reverse(v["updated"].as_u64().unwrap_or_default()));
        Ok(json!({"ok":true,"items":pins}))
    }
    pub fn pin(&self, store: &Store, data: &Value, table: &Table) -> io::Result<Entry> {
        let mut entry = self.get(data)?.clone();
        if entry.trashed {
            return Err(bad("Restore the file before pinning it."));
        }
        let board = data["board"]
            .as_str()
            .filter(|s| board_id(s))
            .ok_or_else(|| bad("Choose a dashboard."))?;
        let label = data["label"].as_str().unwrap_or_default().trim();
        if !clean(label, 64) {
            return Err(bad("Give the chart a short name without slashes."));
        }
        let recipe: Recipe =
            serde_json::from_value(data["recipe"].clone()).map_err(|_| bad("Choose a calculation."))?;
        let replacing = data["pin"].as_str();
        let other = self
            .items
            .iter()
            .flat_map(|f| f.pins.iter())
            .filter(|p| Some(p.id.as_str()) != replacing)
            .collect::<Vec<_>>();
        if other.len() >= MAX_PINS || other.iter().filter(|r| r.board == board).count() >= PER_BOARD {
            return Err(bad(
                "Keep up to six charts on a board and 32 across this profile, including Trash.",
            ));
        }
        let stats = table.aggregate(&recipe)?;
        if stats.total.is_none() || stats.matches == 0 {
            return Err(bad("Choose a calculation with matching rows."));
        }
        let mut pin = Pin {
            id: id(),
            board: board.into(),
            label: label.into(),
            recipe,
            stats,
            updated: now(),
            stale: false,
        };
        if let Some(key) = replacing {
            let item = entry
                .pins
                .iter_mut()
                .find(|r| r.id == key)
                .ok_or_else(|| bad("This chart was removed."))?;
            pin.id.clone_from(&item.id);
            *item = pin;
        } else {
            if entry.pins.len() >= PER_FILE {
                return Err(bad("Keep up to four pinned charts per file."));
            }
            entry.pins.push(pin);
        }
        let bytes = entry.bytes(store)?;
        entry.write(store, &bytes)?;
        Ok(entry)
    }
    pub fn unpin(&self, store: &Store, data: &Value) -> io::Result<Entry> {
        let mut entry = self.get(data)?.clone();
        let pos = entry
            .pins
            .iter()
            .position(|p| data["pin"] == p.id)
            .ok_or_else(|| bad("This chart was removed."))?;
        entry.pins.remove(pos);
        let bytes = entry.bytes(store)?;
        entry.write(store, &bytes)?;
        Ok(entry)
    }
}
