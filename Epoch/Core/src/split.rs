/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! In-window split decisions. The Qt adapter supplies live tab identities and
//! origins, never webpage text. Layout is independent of tab order and pinning.
//! The live pairs use window-local IDs. Spaces and session restore remap them.

use std::collections::{HashMap, HashSet};

use serde::{Deserialize, Serialize};
use serde_json::{Value, json};

mod batch;
mod selection;

const HANDLE: u32 = 8;
const MIN_PANE: u32 = 280;

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
pub(crate) struct Pair {
    pub left: u64,
    pub right: u64,
    pub ratio: u32, // Left share in thousandths.
}

impl Pair {
    fn contains(&self, id: u64) -> bool {
        self.left == id || self.right == id
    }

    fn partner(&self, id: u64) -> u64 {
        if self.left == id { self.right } else { self.left }
    }

    pub(crate) fn valid(&self) -> bool {
        self.left != self.right && (200..=800).contains(&self.ratio)
    }
}

// Keep only complete, disjoint pairs when remapping identities for Spaces or a session.
pub(crate) fn remap(pairs: &[Pair], slots: &HashMap<u64, u64>) -> Vec<Pair> {
    let mut used = HashSet::new();
    pairs
        .iter()
        .filter_map(|pair| {
            let pair = Pair {
                left: *slots.get(&pair.left)?,
                right: *slots.get(&pair.right)?,
                ratio: pair.ratio,
            };
            if !pair.valid() || used.contains(&pair.left) || used.contains(&pair.right) {
                return None;
            }
            used.extend([pair.left, pair.right]);
            Some(pair)
        })
        .collect()
}

#[derive(Deserialize)]
struct Tab {
    id: u64,
    recent: u64,
    origin: String,
}

#[derive(Deserialize)]
struct Request {
    op: String,
    #[serde(default)]
    active: u64,
    other: Option<u64>,
    tabs: Vec<Tab>,
    pairs: Vec<Pair>,
}

fn error(message: &str) -> Value {
    json!({"ok":false,"message":message})
}

fn decide(mut q: Request) -> Value {
    if q.tabs.len() > 4096 || q.pairs.len() > 2048 {
        return error("Too many tabs for split view");
    }
    let mut ids = HashSet::new();
    q.tabs
        .retain(|t| t.id != 0 && crate::reading::web_url(&t.origin).is_ok() && ids.insert(t.id));
    let mut used = HashSet::new();
    q.pairs.retain(|pair| {
        if !pair.valid()
            || !ids.contains(&pair.left)
            || !ids.contains(&pair.right)
            || used.contains(&pair.left)
            || used.contains(&pair.right)
        {
            return false;
        }
        used.extend([pair.left, pair.right]);
        true
    });
    let active = q.active;
    let eligible = ids.contains(&active);
    let mut focus = active;
    let current = q.pairs.iter().position(|pair| pair.contains(active));
    let partner = current.map(|i| q.pairs[i].partner(active));
    let mut candidates = Vec::new();
    if eligible && matches!(q.op.as_str(), "join" | "menu") {
        q.tabs.sort_by_key(|t| std::cmp::Reverse(t.recent));
        candidates.extend(
            q.tabs
                .iter()
                .map(|t| t.id)
                .filter(|id| *id != active && Some(*id) != partner),
        );
    }
    match q.op.as_str() {
        "join" => {
            if !eligible {
                return error("Choose a web tab to split");
            }
            let Some(other) = q
                .other
                .or_else(|| candidates.iter().copied().find(|id| !used.contains(id)))
            else {
                return error("Open another web tab or choose Split with from the tab menu");
            };
            if !candidates.contains(&other) {
                return error("Choose another web tab in this window");
            }
            // Only an explicit menu choice can take a tab out of an existing split.
            q.pairs.retain(|p| !p.contains(active) && !p.contains(other));
            q.pairs.push(Pair {
                left: active,
                right: other,
                ratio: 500,
            });
        }
        "leave" | "swap" | "other" => {
            let Some(index) = current else {
                return error("This tab isn’t split");
            };
            match q.op.as_str() {
                "swap" => {
                    let pair = &mut q.pairs[index];
                    std::mem::swap(&mut pair.left, &mut pair.right);
                    pair.ratio = 1000 - pair.ratio;
                }
                "other" => focus = q.pairs[index].partner(active),
                _ => {
                    q.pairs.remove(index);
                }
            }
        }
        "menu" | "sync" => {}
        _ => return error("Unknown split action"),
    }
    candidates.truncate(20);
    let pair = q.pairs.iter().find(|p| p.contains(focus));
    json!({"ok":true, "pairs":q.pairs,"pair":pair,"focus":focus,"eligible":eligible,"choices":candidates})
}

fn layout(p: &Value) -> Option<Value> {
    let width = u32::try_from(p["width"].as_u64()?).ok()?;
    if !(MIN_PANE * 2 + HANDLE..=1_000_000).contains(&width) {
        return Some(json!({"ok":true,"show":false}));
    }
    let space = width - HANDLE;
    let minimum = MIN_PANE.max(space.div_ceil(5));
    let maximum = space - minimum;
    let ratio = if let Some(cursor) = p["x"].as_i64() {
        let clamped = cursor.clamp(minimum as i64, maximum as i64) as u32;
        (clamped * 1000 + space / 2) / space
    } else {
        p["ratio"].as_u64().unwrap_or(500).clamp(200, 800) as u32
    };
    let left = ((space * ratio + 500) / 1000).clamp(minimum, maximum);
    Some(json!({"ok":true,"show":true,"left":left,"right":space-left,"handle":HANDLE,"ratio":ratio}))
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 2 * 1024 * 1024 {
        return None;
    }
    Some(
        match method {
            "plan" => decide(serde_json::from_str(data).ok()?),
            "batch" => batch::plan(data)?,
            "pick" | "selection" | "reorder" | "transfer" => selection::plan(method,data)?,
            "layout" => layout(&serde_json::from_str(data).ok()?)?,
            _ => return None,
        }
        .to_string(),
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    fn plan(op: &str, active: u64, other: Option<u64>, pairs: Value) -> Value {
        let mut tabs: Vec<_> = (1..=8)
            .map(|id| json!({"id":id,"recent":id,"origin":"https://shore.test"}))
            .collect();
        for (i, url) in [
            "about:notes",
            "file:///tmp/x",
            "https://me:secret@example.com",
            "data:text/plain,x",
        ]
        .iter()
        .enumerate()
        {
            tabs.push(json!({"id":9+i,"recent":90,"origin":url}));
        }
        let q = json!({"op":op,"active":active,"other":other,"tabs":tabs,"pairs":pairs});
        decide(serde_json::from_value(q).unwrap())
    }

    #[test]
    fn pairs_use_recent_web_tabs_and_exclude_privileged_pages() {
        let res = plan("join", 1, None, json!([]));
        assert_eq!(res["pair"], json!({"left":1,"right":8,"ratio":500}));
        let list = plan("menu", 1, None, res["pairs"].clone());
        assert_eq!(list["choices"], json!([7, 6, 5, 4, 3, 2]));
        for id in [0, 1, 9, 10, 11, 12, 100] {
            assert_eq!(plan("join", 1, Some(id), json!([]))["ok"], false);
        }
        assert_eq!(plan("join", 10, None, json!([]))["ok"], false);
    }

    #[test]
    fn automatic_choice_preserves_other_pairs_and_explicit_repairing_releases_both_sides() {
        let prior = json!([{"left":1,"right":8,"ratio":620}]);
        let res = plan("join", 3, None, prior);
        assert_eq!(res["pair"]["right"], 7);
        let swapped = plan("swap", 8, None, res["pairs"].clone());
        assert_eq!(swapped["pair"], json!({"left":8,"right":1,"ratio":380}));
        assert_eq!(plan("other", 8, None, swapped["pairs"].clone())["focus"], 1);
        let joined = plan("join", 8, Some(3), swapped["pairs"].clone());
        assert_eq!(joined["pairs"], json!([{"left":8,"right":3,"ratio":500}]));
        assert_eq!(plan("leave", 3, None, joined["pairs"].clone())["pairs"], json!([]));
    }

    #[test]
    fn moved_duplicated_or_ineligible_tabs_cannot_leave_stale_pairs() {
        let pair = json!({"left":2,"right":4,"ratio":500});
        let res = plan(
            "sync",
            2,
            None,
            json!([
                {"left":1,"right":99,"ratio":500},
                {"left":3,"right":3,"ratio":500},
                {"left":2,"right":5,"ratio":1},pair,
                {"left":4,"right":8,"ratio":500},
                {"left":8,"right":10,"ratio":500}
            ]),
        );
        assert_eq!(res["pairs"], json!([pair]));
    }

    #[test]
    fn geometry_remembers_the_ratio_on_tight_windows_and_clamps_offscreen_drags() {
        let v = |p: Value| layout(&p).unwrap();
        assert_eq!(v(json!({"width":567}))["show"], false);
        let small = v(json!({"width":568,"ratio":780}));
        assert_eq!(small["left"], 280);
        assert_eq!(small["ratio"], 780);
        for x in [-1000, 0, 500, 700, 4000] {
            let r = v(json!({"width":1208,"x":x}));
            let (left, right) = (r["left"].as_u64().unwrap(), r["right"].as_u64().unwrap());
            assert_eq!(left + right, 1200);
            assert!(left >= 280 && right >= 280);
        }
        assert_eq!(v(json!({"width":4008,"x":-1}))["ratio"], 200);
    }
}
