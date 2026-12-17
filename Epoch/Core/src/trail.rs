/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! A per-tab, memory-only tree. Navigation API keys identify visits on the
//! real history line. A new navigation after Back does not erase the old fork.

use crate::page_context;
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet};
use url::Url;

const PER_TAB: usize = 300;
const MAX_TABS: usize = 256;
const MAX_NODES: usize = 4096;

#[derive(Default)]
pub(crate) struct Trails {
    tabs: HashMap<i64, Tree>,
    sequence: u64,
    count: usize,
}

#[derive(Default)]
struct Tree {
    nodes: Vec<Node>,
    current: Option<u64>,
    revision: u64,
}

struct Node {
    id: u64,
    parent: Option<u64>,
    key: String,
    url: Url,
    title: String,
}

#[derive(Default, Deserialize)]
#[serde(default)]
struct Request {
    tab: i64,
    id: u64,
    revision: u64,
    key: String,
    title: String,
    url: String,
    filter: String,
    private: bool,
}

fn address(raw: &str) -> Option<Url> {
    let mut url = page_context::restorable(raw)?;
    url.set_fragment(None);
    Some(url)
}

fn caption(title: &str) -> String {
    title
        .chars()
        .filter(|&c| !c.is_control() && !matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        .take(200)
        .collect::<String>()
        .trim()
        .to_owned()
}

impl Tree {
    fn visit(&mut self, p: Request, url: Url, serial: u64) {
        let title = caption(&p.title);
        // Fragments and reloads stay at the same stop. Repeated URLs reached
        // via different pages are distinct visits, even when steps are reused.
        let known = self
            .nodes
            .iter()
            .rposition(|node| node.key == p.key && node.url == url)
            .or_else(|| {
                self.nodes
                    .iter()
                    .rposition(|node| Some(node.id) == self.current && node.url == url)
            });
        if let Some(index) = known {
            let node = &mut self.nodes[index];
            if self.current != Some(node.id) || node.key != p.key {
                self.revision = serial;
            }
            node.key = p.key;
            if !title.is_empty() {
                node.title = title;
            }
            self.current = Some(node.id);
            return;
        }
        if self.nodes.len() >= PER_TAB {
            let removed = self.nodes.remove(0);
            for item in &mut self.nodes {
                if item.parent == Some(removed.id) {
                    item.parent = None;
                }
            }
            if self.current == Some(removed.id) {
                self.current = None;
            }
        }
        self.nodes.push(Node {
            id: serial,
            parent: self.current,
            key: p.key,
            title,
            url,
        });
        self.current = Some(serial);
        self.revision = serial;
    }

    fn rows(&self, filter: &str) -> Value {
        let mut branches = HashMap::<u64, Vec<&Node>>::new();
        let mut active = HashSet::new();
        let mut cursor = self.current;
        for node in self.nodes.iter().rev() {
            if cursor == Some(node.id) {
                active.insert(node.id);
                cursor = node.parent;
            }
            branches.entry(node.parent.unwrap_or_default()).or_default().push(node);
        }
        let query = filter.chars().take(128).collect::<String>().to_lowercase();
        let terms = query.split_whitespace().collect::<Vec<_>>();
        let mut rows = Vec::new();
        let mut stack = Vec::new();
        let mut lanes = 0;
        // The first child continues its parent's lane. Forks use a parallel lane.
        if let Some(roots) = branches.get(&0) {
            for root in roots {
                stack.push((*root, 0usize));
            }
        }
        while let Some((n, lane)) = stack.pop() {
            let host = n.url.host_str().unwrap_or_default();
            let title = if n.title.is_empty() { host } else { n.title.as_str() };
            let matches = terms.is_empty() || {
                let text = format!("{title} {}", n.url).to_lowercase();
                terms.iter().all(|word| text.contains(word))
            };
            if matches {
                rows.push(json!({"id":n.id,"parent":n.parent.unwrap_or_default(),"lane":lane,
                    "host":host,"title":title,"url":n.url.as_str(),"current":self.current==Some(n.id),
                    "active":active.contains(&n.id)}));
            }
            if let Some(children) = branches.get(&n.id) {
                for (i, child) in children.iter().enumerate() {
                    let col = if i + 1 == children.len() {
                        lane
                    } else {
                        lanes += 1;
                        lanes
                    };
                    stack.push((*child, col));
                }
            }
        }
        json!({"ok":true,"rows":rows,"revision":self.revision,"count":self.nodes.len(),"branches":lanes+usize::from(!self.nodes.is_empty())})
    }
}

impl Trails {
    fn remove(&mut self, tab: i64) {
        if let Some(old) = self.tabs.remove(&tab) {
            self.count -= old.nodes.len();
        }
    }

    fn visit(&mut self, p: Request) {
        self.sequence += 1;
        let Some(url) = address(&p.url).filter(|_| !p.key.is_empty() && p.key.len() <= 128) else {
            // Do not connect later visits across a URL we deliberately omitted.
            if let Some(tree) = self.tabs.get_mut(&p.tab)
                && tree.current.take().is_some()
            {
                tree.revision = self.sequence;
            }
            return;
        };
        let tab = p.tab;
        let tree = self.tabs.entry(tab).or_default();
        let before = tree.nodes.len();
        tree.visit(p, url, self.sequence);
        self.count += tree.nodes.len() - before;
        while self.tabs.len() > MAX_TABS || self.count > MAX_NODES {
            let Some((&oldest, _)) = self
                .tabs
                .iter()
                .filter(|(k, _)| **k != tab)
                .min_by_key(|(_, t)| t.revision)
            else {
                break;
            };
            self.remove(oldest);
        }
    }

    fn call(&mut self, method: &str, p: Request) -> Option<Value> {
        if p.private {
            return None;
        }
        if method == "clear" {
            self.tabs.clear();
            self.count = 0;
            return Some(Value::Null);
        }
        if p.tab == 0 {
            return None;
        }
        match method {
            "visit" => self.visit(p),
            "title" => {
                let tree = self.tabs.get_mut(&p.tab)?;
                let item = tree.nodes.iter_mut().rev().find(|n| Some(n.id) == tree.current)?;
                if !p.title.is_empty() && address(&p.url)? == item.url {
                    item.title = caption(&p.title);
                }
            }
            "close" => self.remove(p.tab),
            "list" => {
                return Some(
                    self.tabs
                        .get(&p.tab)
                        .map_or_else(|| Tree::default().rows(""), |tree| tree.rows(&p.filter)),
                );
            }
            "select" => {
                let tree = self.tabs.get(&p.tab)?;
                if tree.revision != p.revision {
                    return None;
                }
                let node = tree.nodes.iter().find(|n| n.id == p.id)?;
                return Some(
                    json!({"ok":true,"key":node.key,"url":node.url.as_str(),"current":tree.current==Some(p.id)}),
                );
            }
            _ => return None,
        }
        Some(Value::Null)
    }

    pub(crate) fn handle(&mut self, method: &str, input: &str) -> String {
        (input.len() <= 32 * 1024)
            .then(|| serde_json::from_str(input).ok())
            .flatten()
            .and_then(|p| self.call(method, p))
            .unwrap_or_else(|| json!({"ok":false}))
            .to_string()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn ask(t: &mut Trails, method: &str, data: Value) -> Value {
        serde_json::from_str(&t.handle(method, &data.to_string())).unwrap()
    }
    fn visit(t: &mut Trails, key: &str, suffix: &str) {
        ask(
            t,
            "visit",
            json!({"tab":1,"key":key,"url":format!("https://shore.test/{suffix}")}),
        );
    }

    #[test]
    fn back_then_elsewhere_keeps_the_old_fork_and_checks_a_fresh_revision() {
        let mut t = Trails::default();
        for (key, url) in [
            ("a", "index"),
            ("b", "reef"),
            ("c", "cliffs"),
            ("a", "index"),
            ("d", "lagoon"),
        ] {
            visit(&mut t, key, url);
        }
        let tree = ask(&mut t, "list", json!({"tab":1}));
        assert_eq!(tree["branches"], 2);
        let rows = tree["rows"].as_array().unwrap();
        assert_eq!(rows.len(), 4);
        assert_eq!(rows[2]["parent"], rows[1]["id"]);
        assert_eq!(rows[3]["parent"], rows[0]["id"]);
        assert_eq!(rows[3]["current"], true);
        assert_eq!(rows[2]["active"], false);
        assert_eq!(rows[0]["active"], true);
        let selection = json!({"tab":1,"id":rows[1]["id"],"revision":tree["revision"]});
        assert_eq!(ask(&mut t, "select", selection.clone())["key"], "b");
        visit(&mut t, "a", "index");
        assert_eq!(ask(&mut t, "select", selection)["ok"], false);
        visit(&mut t, "d", "lagoon");
        assert_eq!(t.count, 4);
        assert_eq!(ask(&mut t, "list", json!({"tab":2}))["count"], 0);
        ask(&mut t, "close", json!({"tab":1}));
        assert_eq!(t.count, 0);
    }

    #[test]
    fn reload_fragments_and_titles_are_coalesced_but_distinct_visits_are_kept() {
        let mut t = Trails::default();
        visit(&mut t, "a", "index");
        visit(&mut t, "a2", "index#near");
        ask(
            &mut t,
            "title",
            json!({"tab":1,"url":"https://shore.test/index","title":"Low\u{202e} tide"}),
        );
        ask(
            &mut t,
            "title",
            json!({"tab":1,"url":"https://other.test/","title":"Wrong page"}),
        );
        visit(&mut t, "b", "sands");
        visit(&mut t, "c", "index");
        assert_eq!(t.count, 3);
        let filtered = ask(&mut t, "list", json!({"tab":1,"filter":"LOW shore"}));
        assert_eq!(filtered["rows"].as_array().unwrap().len(), 1);
        assert_eq!(filtered["rows"][0]["title"], "Low tide");
        visit(&mut t, "a2", "index#far");
        assert_eq!(t.count, 3);
        assert_eq!(ask(&mut t, "list", json!({"tab":1}))["rows"][0]["current"], true);
    }

    #[test]
    fn credentials_and_private_data_have_no_entries_and_clearing_drops_open_dialog_ids() {
        let mut t = Trails::default();
        for url in [
            "file:///etc/hosts",
            "data:,ignore",
            "https://u:pw@test.test/",
            "https://example.test/ok?access_token=secret",
            "https://example.test/ok#code=secret",
        ] {
            ask(&mut t, "visit", json!({"tab":1,"url":url,"key":"secret"}));
        }
        ask(
            &mut t,
            "visit",
            json!({"tab":1,"private":true,"url":"https://example.test/","key":"a"}),
        );
        assert!(t.tabs.is_empty());
        visit(&mut t, "a", "reef");
        let before = ask(&mut t, "list", json!({"tab":1}));
        ask(&mut t, "clear", json!({}));
        visit(&mut t, "a", "reef");
        let after = ask(
            &mut t,
            "select",
            json!({"tab":1,"id":before["rows"][0]["id"],"revision":before["revision"]}),
        );
        assert_eq!(after["ok"], false);
    }

    #[test]
    fn bounded_pruning_keeps_new_pages_reachable_and_drops_dangling_edges() {
        let mut t = Trails::default();
        for i in 0..PER_TAB + 10 {
            let name = i.to_string();
            visit(&mut t, &name, &name);
        }
        let data = ask(&mut t, "list", json!({"tab":1}));
        let rows = data["rows"].as_array().unwrap();
        assert_eq!(rows.len(), PER_TAB);
        assert_eq!(rows[0]["parent"], 0);
        assert_eq!(rows.last().unwrap()["current"], true);
        for id in 2..=MAX_TABS + 5 {
            ask(
                &mut t,
                "visit",
                json!({"tab":id,"url":"https://example.test/","key":"a"}),
            );
        }
        assert_eq!(t.tabs.len(), MAX_TABS);
        assert_eq!(t.count, MAX_TABS);
        assert!(!t.tabs.contains_key(&1));
    }
}
