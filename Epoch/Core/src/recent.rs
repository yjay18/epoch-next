/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! A window snapshots its strip once on Control-Tab. Only position numbers
//! and native activation counters leave Qt. No renderer is asked for a title,
//! thumbnail, address or recency signal and private tabs stay in their window.
use serde::Deserialize;
use serde_json::{Value, json};
use std::cmp::Reverse;

const MAX: usize = 2048;
#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Snapshot {
    active: usize,
    times: Vec<u64>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Step {
    cursor: usize,
    count: usize,
    #[serde(default)]
    gone: Vec<usize>,
    reverse: bool,
    rows: usize,
    #[serde(default)]
    commit: bool,
}

fn order(snapshot: Snapshot) -> Option<Value> {
    let n = snapshot.times.len();
    if !(2..=MAX).contains(&n) || snapshot.active >= n {
        return None;
    }
    let mut order: Vec<_> = (0..n).collect();
    order.sort_unstable_by_key(|&i| (i != snapshot.active, Reverse(snapshot.times[i]), i));
    Some(json!({"order":order,"idle":3000,"delay":135}))
}

fn step(s: Step) -> Option<Value> {
    if !(2..=MAX).contains(&s.count) || s.cursor >= s.count || s.gone.len() >= s.count || s.rows == 0 {
        return None;
    }
    let mut alive = vec![true; s.count];
    for removed in s.gone {
        if removed == 0 || !*alive.get(removed)? {
            return None;
        }
        alive[removed] = false;
    }
    let count = alive.iter().filter(|&&live| live).count();
    if count < 2 {
        return None;
    }
    let mut cursor = s.cursor;
    if !s.commit || !alive[cursor] {
        loop {
            cursor = if s.reverse {
                (cursor + s.count - 1) % s.count
            } else {
                (cursor + 1) % s.count
            };
            if alive[cursor] {
                break;
            }
        }
    }
    let position = alive[..cursor].iter().filter(|&&live| live).count();
    let rows = s.rows.min(7).min(count);
    let offset = position.saturating_sub(rows / 2).min(count - rows);
    let visible = alive
        .iter()
        .enumerate()
        .filter(|(_, live)| **live)
        .skip(offset)
        .take(rows)
        .map(|(slot, _)| slot)
        .collect::<Vec<_>>();
    Some(json!({"cursor":cursor,"position":position+1,"total":count,"rows":visible}))
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 64 * 1024 {
        return None;
    }
    let value = match method {
        "order" => order(serde_json::from_str(data).ok()?)?,
        "step" => step(serde_json::from_str(data).ok()?)?,
        _ => return None,
    };
    Some(value.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    fn choose(cursor: usize, gone: &[usize], reverse: bool, commit: bool) -> Value {
        step(Step {
            cursor,
            count: 6,
            gone: gone.to_vec(),
            reverse,
            rows: 4,
            commit,
        })
        .unwrap()
    }
    #[test]
    fn current_is_first_and_ties_preserve_strip_order() {
        let v = order(Snapshot {
            active: 2,
            times: vec![0, 15, 12, 15, 0, u64::MAX],
        })
        .unwrap();
        assert_eq!(v["order"], json!([2, 5, 1, 3, 0, 4]));
        assert_eq!(v["idle"], 3000);
        assert!(v["delay"].as_u64().unwrap() < 200);
        assert!(
            order(Snapshot {
                active: 2,
                times: vec![1, 2]
            })
            .is_none()
        );
        assert!(
            order(Snapshot {
                active: 0,
                times: vec![0]
            })
            .is_none()
        );
    }
    #[test]
    fn wraps_both_ways_without_advancing_on_commit() {
        let first = choose(0, &[], false, false);
        assert_eq!(first["cursor"], 1);
        assert_eq!(first["rows"], json!([0, 1, 2, 3]));
        assert_eq!(choose(1, &[], true, false)["cursor"], 0);
        let last = choose(0, &[], true, false);
        assert_eq!(last["cursor"], 5);
        assert_eq!(last["rows"], json!([2, 3, 4, 5]));
        assert_eq!(choose(5, &[], false, false)["cursor"], 0);
        assert_eq!(choose(5, &[], false, true), last);
    }
    #[test]
    fn missing_targets_are_removed_from_the_snapshot_and_invalid_sources_abort() {
        let v = choose(1, &[1, 2, 4], false, true);
        assert_eq!(v, json!({"cursor":3,"position":2,"total":3,"rows":[0,3,5]}));
        assert_eq!(choose(5, &[3, 4, 5], true, true)["cursor"], 2);
        for gone in [vec![0], vec![2, 2], vec![6], vec![1, 2, 3, 4, 5]] {
            assert!(
                step(Step {
                    count: 6,
                    cursor: 2,
                    reverse: true,
                    rows: 5,
                    commit: true,
                    gone
                })
                .is_none()
            );
        }
        let max = order(Snapshot {
            active: 101,
            times: vec![42; MAX],
        })
        .unwrap();
        assert_eq!(max["order"][0], 101);
        assert_eq!(max["order"][101], 100);
        assert!(handle("order", r#"{"active":0,"times":[1,9],"url":"not accepted"}"#).is_none());
    }
}
