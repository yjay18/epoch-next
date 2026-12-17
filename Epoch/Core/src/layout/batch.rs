/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Undo one reviewed close. Ladybird owns the history and its retention.
//! This record contains only tab keys, strip order and affected relationships.
//! Restoring a batch must never reorder tabs which stayed open.
use super::{MAX_RECORD, MAX_TABS, Tab, Window, groups, split};
use groups::Group;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use split::Pair;
use std::collections::{HashMap, HashSet};

#[derive(Deserialize, Serialize, Default)]
#[serde(deny_unknown_fields)]
struct Batch {
    version: u8,
    order: Vec<u64>,
    splits: Vec<Pair>,
    groups: Vec<Group>,
}

#[derive(Deserialize)]
struct Closing {
    #[serde(flatten)]
    window: Window,
    selected: Vec<u64>,
}

#[derive(Deserialize)]
struct Reopening {
    #[serde(flatten)]
    window: Window,
    returning: Vec<Tab>,
    original: bool,
}

impl Closing {
    fn archive(self) -> Option<Value> {
        let w = self.window;
        let slots = w.slots()?;
        let ids = slots.iter().map(|(&id, &index)| (index, id)).collect();
        let wanted: HashSet<_> = self.selected.iter().copied().collect();
        if wanted.len() != self.selected.len() || wanted.is_empty() || wanted.len() >= slots.len() {
            return None;
        }
        let mut previous = None;
        for id in &self.selected {
            let at = *slots.get(id)?;
            if w.tabs[at as usize].pinned || previous.is_some_and(|p| p >= at) {
                return None;
            }
            previous = Some(at);
        }
        let pairs = split::remap(&w.splits, &ids);
        if pairs.len() != w.splits.len()
            || pairs
                .iter()
                .any(|pair| wanted.contains(&pair.left) != wanted.contains(&pair.right))
        {
            return None;
        }
        let pinned = w.tabs.iter().map(|t| t.pinned).collect::<Vec<_>>();
        let indices = (0..w.tabs.len() as u64).map(|i| (i, i)).collect();
        let mut groups = groups::remap(&w.groups, &indices, &pinned, &w.splits);
        for group in &mut groups {
            for id in &mut group.slots {
                *id = w.tabs[*id as usize].id;
            }
        }
        groups.retain(|g| g.slots.iter().any(|id| wanted.contains(id)));
        let record = Batch {
            version: 1,
            order: w.tabs.iter().map(|t| t.id).collect(),
            splits: pairs.into_iter().filter(|p| wanted.contains(&p.left)).collect(),
            groups,
        };
        let text = serde_json::to_string(&record).ok()?;
        (text.len() <= MAX_RECORD).then(|| json!({"record":text}))
    }
}

impl Batch {
    // Invalid optional layout data must not strand the real session rows.
    fn read(text: &str, returning: &[Tab]) -> Option<Self> {
        if text.len() > MAX_RECORD {
            return None;
        }
        let batch: Self = serde_json::from_str(text).ok()?;
        if batch.version != 1
            || batch.order.len() > MAX_TABS
            || batch.splits.len() > returning.len() / 2
            || batch.groups.len() > 50
        {
            return None;
        }
        let mut seen = HashSet::new();
        let mut expected = returning.iter().peekable();
        for id in &batch.order {
            if *id == 0 || *id > i64::MAX as u64 || !seen.insert(*id) {
                return None;
            }
            if expected.peek().is_some_and(|t| t.id == *id) {
                expected.next();
            }
        }
        expected.next().is_none().then_some(batch)
    }

    fn positions(&self, live: &HashMap<u64, u64>, arriving: &[Tab], pins: usize, original: bool) -> Vec<usize> {
        // Put a run after its nearest surviving predecessor, or before its
        // original successor when the run was at the front. A reordered live
        // strip always wins, and new pins cannot be displaced.
        let mut order = self.order.iter().copied();
        let mut left = None;
        let mut cursor = pins;
        let mut positions = Vec::with_capacity(arriving.len());
        let mut right = None;
        if original {
            right = self.order.iter().find_map(|id| live.get(id).copied());
        }
        for tab in arriving {
            for id in order.by_ref() {
                if id == tab.id {
                    break;
                }
                if let Some(&slot) = live.get(&id) {
                    left = Some(slot + 1);
                }
            }
            let candidate = if original { left.or(right) } else { None };
            cursor = cursor.max(candidate.map_or(live.len(), |n| n as usize));
            positions.push(cursor + positions.len());
        }
        positions
    }
}

impl Reopening {
    fn restore(self) -> Option<Value> {
        let mut w = self.window;
        let live = w.slots()?;
        let pins = w.tabs.iter().take_while(|t| t.pinned).count();
        if self.returning.is_empty()
            || live.len() + self.returning.len() > MAX_TABS
            || self.returning.iter().any(|t| t.pinned)
            || w.tabs[pins..].iter().any(|t| t.pinned)
        {
            return None;
        }
        let batch = Batch::read(&w.record, &self.returning).unwrap_or_default();
        let positions = batch.positions(&live, &self.returning, pins, self.original);
        let before = w.tabs.iter().map(|t| t.id).collect::<Vec<_>>();
        let mut restored = HashMap::new();
        let mut incoming = self.returning.into_iter();
        let mut current = w.tabs.into_iter();
        let mut merged = Vec::with_capacity(positions.len() + live.len());
        for index in 0..positions.len() + live.len() {
            let tab = if positions.get(restored.len()) == Some(&index) {
                let t = incoming.next()?;
                restored.insert(t.id, index as u64);
                t
            } else {
                current.next()?
            };
            merged.push(tab);
        }
        w.tabs = merged;
        let after = w.slots()?;
        let existing: HashMap<_, _> = before.iter().enumerate().map(|(i, id)| (i as u64, after[id])).collect();
        let added = split::remap(&batch.splits, &restored)
            .into_iter()
            .filter(|p| w.tabs[p.left as usize].web && w.tabs[p.right as usize].web)
            .collect::<Vec<_>>();
        w.splits = split::remap(&w.splits, &existing);
        w.splits.extend_from_slice(&added);
        let pinned = w.tabs.iter().map(|t| t.pinned).collect::<Vec<_>>();
        let mut groups = groups::remap(&w.groups, &existing, &pinned, &w.splits);
        for old in batch.groups {
            let slots: Vec<_> = old.slots.iter().filter_map(|id| restored.get(id).copied()).collect();
            if slots.is_empty() {
                continue;
            }
            // Rejoin a surviving group by member and label, never just by
            // name. A later fold, rename, re-group or deletion stays intact.
            let common = groups.iter_mut().find(|g| {
                self.original
                    && old.name == g.name
                    && old.color == g.color
                    && g.slots.iter().any(|&i| {
                        old.slots.contains(&w.tabs[i as usize].id) && live.contains_key(&w.tabs[i as usize].id)
                    })
            });
            if let Some(group) = common {
                group.slots.extend(slots);
            } else if groups.len() < 50 {
                groups.push(Group { slots, ..old });
            }
        }
        let indices = (0..w.tabs.len() as u64).map(|i| (i, i)).collect();
        w.groups = groups::remap(&groups, &indices, &pinned, &w.splits);
        let mut response = json!({"positions":positions,"groups":w.groups,"splits":added});
        response["record"] = w.save()?["record"].take();
        Some(response)
    }
}

pub(super) fn plan(method: &str, data: &str) -> Option<Value> {
    match method {
        "archive" => serde_json::from_str::<Closing>(data).ok()?.archive(),
        "reopen" => serde_json::from_str::<Reopening>(data).ok()?.restore(),
        _ => None,
    }
}

#[cfg(test)]
mod tests;
