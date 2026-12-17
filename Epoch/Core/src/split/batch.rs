/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Batch actions describe positions, never page data. A split remains intact
//! even when the panes are several tabs apart or in reverse strip order.

use super::{Pair, error, remap};
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::HashMap;

#[derive(Deserialize)]
struct Request {
    op: String,
    count: usize,
    pinned: usize,
    active: usize,
    pairs: Vec<Pair>,
    private: bool,
}

pub(super) fn peers(count: usize, pairs: &[Pair]) -> Option<Vec<Option<usize>>> {
    if count > 4096 || pairs.len() > count / 2 {
        return None;
    }
    let mut peers = vec![None; count];
    for pair in pairs {
        let a = usize::try_from(pair.left).ok()?;
        let b = usize::try_from(pair.right).ok()?;
        if !pair.valid() || a >= count || b >= count || peers[a].is_some() || peers[b].is_some() {
            return None;
        }
        peers[a] = Some(b);
        peers[b] = Some(a);
    }
    Some(peers)
}

pub(super) fn plan(data: &str) -> Option<Value> {
    let q: Request = serde_json::from_str(data).ok()?;
    if q.active >= q.count || q.pinned > q.count {
        return None;
    }
    let peers = peers(q.count, &q.pairs)?;
    let partner = peers[q.active].unwrap_or(q.active);
    let first = q.active.min(partner);
    let last = q.active.max(partner);
    match q.op.as_str() {
        "move-window" => {
            if q.private {
                return Some(error("Use a regular window to move these tabs"));
            }
            let mut tabs = vec![first];
            if last != first {
                tabs.push(last);
            }
            if q.count == tabs.len() {
                return Some(error("There are no other tabs in this window"));
            }
            let mapping = tabs
                .iter()
                .enumerate()
                .map(|(i, t)| (*t as u64, i as u64))
                .collect::<HashMap<_, _>>();
            Some(json!({"ok":true,"tabs":tabs,"pairs":remap(&q.pairs,&mapping),"focus":usize::from(q.active != first)}))
        }
        "close-others" | "close-right" => {
            let from = if q.op == "close-right" {
                q.pinned.max(last + 1)
            } else {
                q.pinned
            };
            let mut rows = Vec::new();
            for (slot, &peer) in peers.iter().enumerate().skip(from) {
                if slot == first || slot == last {
                    continue;
                }
                // A lower-numbered peer either already owns this row or is on
                // the protected side of the boundary. In both cases skip it.
                match peer {
                    Some(other) if other > slot => rows.push(vec![slot, other]),
                    Some(_) => (),
                    None => rows.push(vec![slot]),
                }
            }
            Some(json!({"ok":true,"rows":rows}))
        }
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn strip(op: &str) -> Value {
        json!({"op":op,"count":11,"pinned":2,"active":4,"private":false,"pairs":[
            {"left":4,"right":6,"ratio":340}, {"left":5,"right":1,"ratio":500},
            {"left":7,"right":3,"ratio":500},{"left":10,"right":8,"ratio":500}
        ]})
    }
    #[test]
    fn closing_never_splits_a_pair_or_selects_a_pin() {
        let mut q = strip("close-others");
        assert_eq!(
            plan(&q.to_string()).unwrap()["rows"],
            json!([[2], [3, 7], [8, 10], [9]])
        );
        q["op"] = json!("close-right");
        assert_eq!(plan(&q.to_string()).unwrap()["rows"], json!([[8, 10], [9]]));
        q["active"] = json!(6);
        q["private"] = json!(true);
        assert_eq!(plan(&q.to_string()).unwrap()["rows"], json!([[8, 10], [9]]));
        q["active"] = json!(10);
        assert_eq!(plan(&q.to_string()).unwrap()["rows"], json!([]));
    }
    #[test]
    fn moving_preserves_focus_strip_order_and_visual_orientation() {
        let mut q = strip("move-window");
        q["active"] = json!(10);
        let p = plan(&q.to_string()).unwrap();
        assert_eq!(p["tabs"], json!([8, 10]));
        assert_eq!(p["pairs"], json!([{"left":1,"right":0,"ratio":500}]));
        assert_eq!(p["focus"], 1);
        q["private"] = json!(true);
        assert_eq!(plan(&q.to_string()).unwrap()["ok"], false);
        q["private"] = json!(false);
        q["active"] = json!(9);
        let p = plan(&q.to_string()).unwrap();
        assert_eq!(p["tabs"], json!([9]));
        assert_eq!(p["pairs"], json!([]));
        assert_eq!(p["focus"], 0);
        q["pairs"] = json!([]);
        q["count"] = json!(1);
        q["active"] = json!(0);
        q["pinned"] = json!(0);
        assert_eq!(plan(&q.to_string()).unwrap()["ok"], false);
    }
    #[test]
    fn overlapping_pairs_and_impossible_strips_are_never_applied() {
        for bad in [3, 4, 7, 10, 11, 45] {
            let mut q = strip("close-others");
            q["pairs"][0]["right"] = json!(bad);
            assert!(plan(&q.to_string()).is_none());
        }
        for (field, invalid) in [("count", 0), ("count", 4097), ("pinned", 12), ("active", 11)] {
            let mut q = strip("close-right");
            q[field] = json!(invalid);
            assert!(plan(&q.to_string()).is_none());
        }
    }
}
