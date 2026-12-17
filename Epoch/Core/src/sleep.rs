/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Plan a requested batch of sleeps. No automatic timers, tab closes, or
//! "same site" guesses. A duplicate has the same complete canonical address,
//! including its fragment, and always has at least one awake keeper.

use crate::page_context;
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet};

#[derive(Deserialize)]
struct Row {
    view: u64,
    url: String,
    #[serde(default)]
    recent: u64,
    #[serde(default)]
    active: bool,
    #[serde(default)]
    pinned: bool,
    #[serde(default)]
    split: bool,
    #[serde(default)]
    eligible: bool,
}
impl Row {
    fn allowed(&self) -> bool {
        self.eligible && !self.active && !self.pinned && !self.split
    }
    fn priority(&self) -> (bool, bool, bool, u64) {
        (self.active, self.pinned, !self.allowed(), self.recent)
    }
}

#[derive(Deserialize)]
struct Request {
    #[serde(default)]
    duplicates: bool,
    tabs: Vec<Row>,
}

fn plan(q: Request) -> Option<Value> {
    if q.tabs.len() > 2048 {
        return None;
    }
    let mut ids = HashSet::new();
    let mut addresses = HashMap::<String, usize>::new();
    let mut hosts = vec![None; q.tabs.len()];

    for (i, t) in q.tabs.iter().enumerate() {
        if t.view == 0 || !ids.insert(t.view) {
            return None;
        }
        let Some(url) = page_context::restorable(&t.url) else {
            continue;
        };
        let Some(host) = url.host_str() else { continue };
        hosts[i] = Some((host.to_owned(), url.as_str().to_owned()));
        let keeper = addresses.entry(url.into()).or_insert(i);
        if q.tabs[*keeper].priority() < t.priority() {
            *keeper = i;
        }
    }
    let mut rows = vec![];
    let mut matches = 0;
    for (i, t) in q.tabs.iter().enumerate() {
        let Some((host, canonical)) = hosts[i].as_ref() else {
            continue;
        };
        if !t.allowed() {
            continue;
        }
        let duplicate = addresses[canonical] != i;
        if duplicate {
            matches += 1;
        }
        if q.duplicates && !duplicate {
            continue;
        }
        rows.push((i, duplicate, host));
    }
    rows.sort_by_key(|(i, duplicate, _)| (!duplicate, q.tabs[*i].recent, *i));
    let choices: Vec<_> = rows
        .into_iter()
        .map(|(i, duplicate, host)| {
            json!({
                "view":q.tabs[i].view, "host":host,"duplicate":duplicate
            })
        })
        .collect();
    Some(json!({"ok":true,"choices":choices,"matches":matches}))
}

pub(crate) fn handle(method: &str, data: &str) -> String {
    let result = (method == "plan" && data.len() <= 10 * 1024 * 1024)
        .then(|| serde_json::from_str::<Request>(data).ok())
        .flatten()
        .and_then(plan);
    result
        .unwrap_or_else(|| json!({"ok":false,"message":"Refresh the tab list and try again"}))
        .to_string()
}

#[cfg(test)]
mod tests {
    use super::*;
    fn row(id: u64, url: &str) -> Value {
        json!({"view":id,"url":url,"eligible":true,"recent":id})
    }
    fn ids(tabs: &[Value], duplicates: bool) -> Vec<u64> {
        let q = json!({"tabs":tabs,"duplicates":duplicates});
        let result = plan(serde_json::from_value(q).unwrap()).unwrap();
        assert!(!result.to_string().contains("hidden-path"));
        result["choices"]
            .as_array()
            .unwrap()
            .iter()
            .map(|v| v["view"].as_u64().unwrap())
            .collect()
    }
    #[test]
    fn protected_and_current_copies_win_over_recency() {
        let mut tabs: Vec<_> = (1..=4)
            .map(|id| row(id, "https://news.test/hidden-path?story=3#translation"))
            .collect();
        assert_eq!(ids(&tabs, true), [1, 2, 3]);
        for key in ["pinned", "active", "split"] {
            tabs[0][key] = json!(true);
            assert_eq!(ids(&tabs, true), [2, 3, 4]);
            tabs[0][key] = json!(false);
        }
        tabs[1]["eligible"] = json!(false);
        assert_eq!(ids(&tabs, true), [1, 3, 4]);
        tabs.remove(1);
        assert_eq!(ids(&tabs, true), [1, 3]);
        assert_eq!(ids(&tabs, false), [1, 3, 4]);
        tabs.truncate(1);
        assert!(ids(&tabs, true).is_empty());
    }
    #[test]
    fn excludes_sensitive_urls_and_never_treats_sections_or_query_variants_as_duplicates() {
        let urls = [
            "https://a.test/p",
            "https://a.test/p#1",
            "https://a.test/p#2",
            "https://a.test/p?q=1",
            "https://a.test/p?q=2",
            "file:///tmp/test",
            "about:notes",
            "https://u:pw@a.test/p",
            "https://a.test/?token=hidden-path",
        ];
        let mut tabs: Vec<_> = urls.iter().enumerate().map(|(i, u)| row(i as u64 + 1, u)).collect();
        assert!(ids(&tabs, true).is_empty());
        assert_eq!(ids(&tabs, false), [1, 2, 3, 4, 5]);
        tabs.push(row(10, urls[1]));
        assert_eq!(ids(&tabs, true), [2]);
        assert_eq!(ids(&tabs, false), [2, 1, 3, 4, 5, 10]);
    }
}
