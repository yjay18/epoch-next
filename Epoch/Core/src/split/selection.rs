/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Temporary strip selection. Only slot numbers, flags and existing layout
//! metadata enter this planner. A title, URL or process ID is never a tab key.
use super::{Pair, batch::peers, remap};
use crate::groups::{self, Group};
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::HashMap;

const LIMIT: usize = 2048;

#[derive(Default, Deserialize)]
struct Strip {
    count: usize,
    pinned: usize,
    #[serde(default)]
    pairs: Vec<Pair>,
    #[serde(default)]
    groups: Vec<Group>,
    #[serde(default)]
    hidden: Vec<usize>,
    private: bool,
}

impl Strip {
    fn check(&self) -> Option<Vec<Option<usize>>> {
        if self.count > LIMIT || self.pinned > self.count {
            return None;
        }
        let partners = peers(self.count, &self.pairs)?;
        if !self.groups.is_empty() {
            let pins = (0..self.count).map(|i| i < self.pinned).collect::<Vec<_>>();
            if !groups::valid(&self.groups, &pins, &self.pairs) {
                return None;
            }
        }
        Some(partners)
    }
}

#[derive(Deserialize)]
struct Request {
    strip: Strip,
    active: usize,
    selected: Vec<usize>,
    // A click supplies an actual visible slot. No member of a folded group
    // should silently become selected by a shift-click over its neighbours.
    slot: Option<usize>,
    #[serde(default)]
    range: bool,
    #[serde(default)]
    loaded: Vec<usize>,
    #[serde(default)]
    pages: Vec<usize>,
    #[serde(default)]
    muted: Vec<usize>,
    destination: Option<Strip>,
    drop: Option<usize>,
}

fn flags(n: usize, list: &[usize]) -> Option<Vec<bool>> {
    if list.len() > n {
        return None;
    }
    let mut bits = vec![false; n];
    for &slot in list {
        if std::mem::replace(bits.get_mut(slot)?, true) {
            return None;
        }
    }
    Some(bits)
}

fn indices(bits: &[bool]) -> Vec<usize> {
    (0..bits.len()).filter(|&i| bits[i]).collect()
}

impl Request {
    fn pick(&self, mut selected: Vec<bool>, partners: &[Option<usize>], hidden: &[bool]) -> Option<Value> {
        let slot = self.slot?;
        if *hidden.get(slot)? {
            return None;
        }
        let active = self.active;
        let mark = |bits: &mut [bool], i: usize, value: bool| {
            bits[i] = value;
            if let Some(peer) = partners[i] {
                bits[peer] = value;
            }
        };
        if self.range {
            selected.fill(false);
            for (i, &folded) in hidden
                .iter()
                .enumerate()
                .take(active.max(slot) + 1)
                .skip(active.min(slot))
            {
                if !folded {
                    mark(&mut selected, i, true);
                }
            }
        } else {
            let add = !selected[slot];
            mark(&mut selected, slot, add);
        }
        mark(&mut selected, active, true);
        let mut picked = indices(&selected);
        if picked.len() < 2 {
            picked.clear();
        }
        Some(json!({"picked":picked}))
    }

    fn survivor(&self, remove: &[bool], loaded: &[bool], hidden: &[bool]) -> Option<usize> {
        // Prefer a tab that is already awake, visible and close to the
        // active one. When equally near, prefer the next tab to the right.
        (0..self.strip.count)
            .filter(|&i| !remove[i])
            .min_by_key(|&i| (!loaded[i], hidden[i], self.active.abs_diff(i), i < self.active))
    }

    fn menu(&self, picked: &[bool], partners: &[Option<usize>], hidden: &[bool]) -> Option<Value> {
        let n = self.strip.count;
        let web = flags(n, &self.pages)?;
        let muted = flags(n, &self.muted)?;
        let loaded = flags(n, &self.loaded)?;
        let selected = indices(picked);
        let loose = |&i: &usize| i >= self.strip.pinned && partners[i].is_none_or(|peer| peer >= self.strip.pinned);
        let closable = selected.iter().copied().filter(loose).collect::<Vec<_>>();
        let pages = selected.iter().copied().filter(|&i| web[i]).collect::<Vec<_>>();
        let closing = flags(n, &closable)?;
        let mut menu = json!({
            "picked":selected, "pin":selected.iter().any(|&i| i >= self.strip.pinned),
            "sound":pages, "mute":pages.iter().any(|&i| !muted[i]),
            "close":closable, "afterClose":self.survivor(&closing,&loaded,hidden),
        });
        if !self.strip.private {
            menu["bookmark"] = json!(pages);
            menu["group"] = json!(closable);
            menu["afterMove"] = json!(self.survivor(picked, &loaded, hidden));
            if (2..=crate::compare::MAX_SOURCES).contains(&pages.len())
                && pages.len() == selected.len()
                && pages.iter().all(|&i| loaded[i])
            {
                menu["compare"] = json!(pages);
            }
            if pages.len() == 2 && pages.iter().all(|&i| loaded[i] && partners[i].is_none()) && selected.len() == 2 {
                menu["split"] = json!(pages);
            }
        }
        Some(menu)
    }

    fn reorder(&self, picked: &[bool]) -> Option<Value> {
        let from = self.slot?;
        let drop = self.drop?;
        let s = &self.strip;
        if !*picked.get(from)? || drop > s.count {
            return None;
        }
        // Pins and loose tabs have separate lanes. Moving one lane cannot
        // change the pin state of any of the tabs in the other.
        let lane = if from < s.pinned {
            0..s.pinned
        } else {
            s.pinned..s.count
        };
        let drop = drop.clamp(lane.start, lane.end);
        let moves = |i: usize| picked[i] && lane.contains(&i);
        let mut order = Vec::with_capacity(s.count);
        order.extend((0..drop).filter(|&i| !moves(i)));
        order.extend((0..s.count).filter(|&i| moves(i)));
        order.extend((drop..s.count).filter(|&i| !moves(i)));
        Some(json!({"order":order}))
    }

    fn transfer(&self, picked: &[bool]) -> Option<Value> {
        let src = &self.strip;
        let dst = self.destination.as_ref()?;
        dst.check()?;
        let selected = indices(picked);
        let total = dst.count + selected.len();
        if src.private || dst.private || total > LIMIT || selected.len() == src.count {
            return None;
        }
        let pins = selected.partition_point(|&i| i < src.pinned);
        let drop = self.drop.unwrap_or(dst.count);
        if drop > dst.count {
            return None;
        }
        let pin_edge = drop.min(dst.pinned);
        let loose_edge = drop.max(dst.pinned);
        let mut prior = HashMap::new();
        for i in 0..dst.count {
            let at = i + if i >= pin_edge { pins } else { 0 } + if i >= loose_edge { selected.len() - pins } else { 0 };
            prior.insert(i as u64, at as u64);
        }
        let mut moved = HashMap::new();
        let mut positions = Vec::with_capacity(selected.len());
        for (index, &slot) in selected.iter().enumerate() {
            let at = if index < pins {
                pin_edge + index
            } else {
                loose_edge + index
            };
            moved.insert(slot as u64, at as u64);
            positions.push(at);
        }
        let mut pairs = remap(&dst.pairs, &prior);
        pairs.extend(remap(&src.pairs, &moved));
        let pinned = (0..total).map(|i| i < dst.pinned + pins).collect::<Vec<_>>();
        let mut groups = groups::remap(&dst.groups, &prior, &pinned, &pairs);
        groups.extend(groups::remap(&src.groups, &moved, &pinned, &pairs));
        if !groups::valid(&groups, &pinned, &pairs) {
            return None;
        }
        let loaded = flags(src.count, &self.loaded)?;
        let hidden = flags(src.count, &src.hidden)?;
        let after = self.survivor(picked, &loaded, &hidden)?;
        let focus = moved.get(&(self.active as u64))?;
        Some(json!({"picked":selected,"positions":positions,"pairs":pairs,"groups":groups,"after":after,"focus":focus}))
    }
}

pub(super) fn plan(op: &str, data: &str) -> Option<Value> {
    let r: Request = serde_json::from_str(data).ok()?;
    let partners = r.strip.check()?;
    let n = r.strip.count;
    let selected = flags(n, &r.selected)?;
    let hidden = flags(n, &r.strip.hidden)?;
    if *hidden.get(r.active)? {
        return None;
    }
    if op == "pick" {
        return r.pick(selected, &partners, &hidden);
    }
    if !selected[r.active]
        || r.selected.len() < 2
        || partners.iter().enumerate().any(|(i, other)| {
            (selected[i] && hidden[i] && other.is_none_or(|j| hidden[j]))
                || other.is_some_and(|j| selected[i] != selected[j])
        })
    {
        return None;
    }
    match op {
        "selection" => r.menu(&selected, &partners, &hidden),
        "reorder" => r.reorder(&selected),
        "transfer" => r.transfer(&selected),
        _ => None,
    }
}

#[cfg(test)]
mod tests;
