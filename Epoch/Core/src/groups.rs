/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Window-local tab grouping. Slot numbers always refer to the supplied strip,
//! never to a renderer, a profile, or the user's live session database.
use crate::split::Pair;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet};
use url::Url;

const LIMIT: usize = 50;
const COLORS: u8 = 7;
const MAX_TABS: usize = 2048;
const INVALID: &str = "The tabs changed. Try again.";
type Result<T> = std::result::Result<T, &'static str>;

fn valid_label(name: &str) -> bool {
    !name.is_empty() && name.trim() == name && name.encode_utf16().count() <= 40 && !name.chars().any(|c| {
        c.is_control()
            || matches!(c,'\u{200b}'|'\u{200e}'|'\u{200f}'|'\u{2028}'..='\u{202e}'|'\u{2060}'..='\u{2069}'|'\u{feff}')
    })
}
fn label(raw: &str) -> Result<String> {
    let name = raw.trim_matches(' ');
    valid_label(name)
        .then(|| name.to_owned())
        .ok_or("Use a group name of 1 to 40 characters")
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
pub(crate) struct Group {
    pub name: String,
    pub color: u8,
    #[serde(default)]
    pub folded: bool,
    pub slots: Vec<u64>,
}

impl Group {
    fn valid(&self) -> bool {
        valid_label(&self.name) && self.color < COLORS
    }
}

pub(crate) fn valid(groups: &[Group], pinned: &[bool], splits: &[Pair]) -> bool {
    if groups.len() > LIMIT {
        return false;
    }
    let mut ids = vec![None; pinned.len()];
    for (i, g) in groups.iter().enumerate() {
        if !g.valid() || g.slots.is_empty() {
            return false;
        }
        for &slot in &g.slots {
            let at = slot as usize;
            if at >= ids.len() || pinned[at] || ids[at].replace(i).is_some() {
                return false;
            }
        }
    }
    splits
        .iter()
        .all(|p| ids.get(p.left as usize) == ids.get(p.right as usize))
}

// A Space may filter pages, merge duplicates, replace indices and change a
// tab's pinned status. A dropped or pinned member cannot keep a stale label.
pub(crate) fn remap(groups: &[Group], slots: &HashMap<u64, u64>, pinned: &[bool], splits: &[Pair]) -> Vec<Group> {
    if groups.len() > LIMIT {
        return vec![];
    }
    let mut owners = vec![None; pinned.len()];
    for (i, g) in groups.iter().enumerate() {
        if !g.valid() {
            continue;
        }
        for at in g.slots.iter().filter_map(|s| slots.get(s)).map(|&s| s as usize) {
            if at < owners.len() && !pinned[at] && owners[at].is_none() {
                owners[at] = Some(i);
            }
        }
    }
    share_pairs(splits, pinned, &mut owners);
    collect(groups, &owners)
}

fn share_pairs(splits: &[Pair], pinned: &[bool], owners: &mut [Option<usize>]) {
    for pair in splits {
        let (l, r) = (pair.left as usize, pair.right as usize);
        if l >= owners.len() || r >= owners.len() {
            continue;
        }
        let shared = if pinned[l] || pinned[r] {
            None
        } else {
            owners[l].or(owners[r])
        };
        owners[l] = shared;
        owners[r] = shared;
    }
}

fn collect(groups: &[Group], owners: &[Option<usize>]) -> Vec<Group> {
    let mut output: Vec<_> = groups
        .iter()
        .map(|g| Group {
            name: g.name.clone(),
            color: g.color,
            folded: g.folded,
            slots: vec![],
        })
        .collect();
    for (i, owner) in owners.iter().enumerate() {
        if let Some(group) = owner {
            output[*group].slots.push(i as u64);
        }
    }
    output.retain(|g| !g.slots.is_empty());
    output.sort_by_key(|g| g.slots[0]);
    output
}

#[derive(Deserialize)]
struct Tab {
    pinned: bool,
    #[serde(default)]
    origin: String,
}

#[derive(Deserialize)]
struct Input {
    tabs: Vec<Tab>,
    #[serde(default)]
    groups: Vec<Group>,
    #[serde(default)]
    splits: Vec<Pair>,
    #[serde(default)]
    selected: Vec<usize>,
    group: Option<usize>,
    name: Option<String>,
    color: Option<u8>,
}

fn next_color(groups: &[Group]) -> u8 {
    (0..COLORS)
        .find(|c| !groups.iter().any(|g| g.color == *c))
        .unwrap_or((groups.len() % COLORS as usize) as u8)
}

fn new_group(groups: &mut Vec<Group>, name: String, color: Option<u8>) -> Result<usize> {
    if groups.len() >= LIMIT {
        return Err("Use up to 50 groups per window");
    }
    let color = color.unwrap_or_else(|| next_color(groups));
    if color >= COLORS {
        return Err("Choose a group color");
    }
    let index = groups.len();
    groups.push(Group {
        name,
        color,
        folded: false,
        slots: vec![],
    });
    Ok(index)
}

fn host(raw: &str) -> Option<String> {
    let url = Url::parse(raw).ok()?;
    if !matches!(url.scheme(), "http" | "https") || !url.username().is_empty() || url.password().is_some() {
        return None;
    }
    let host = url.host_str()?;
    Some(host.strip_prefix("www.").unwrap_or(host).to_owned())
}

// Place each group at the first member, preserving order within groups and
// between ungrouped tabs. Pinned tabs retain their original prefix.
fn grouped_order(owners: &[Option<usize>], groups: &[Group], partners: &[Option<(usize, usize)>]) -> Vec<usize> {
    let mut buckets = vec![Vec::<usize>::new(); groups.len()];
    let mut visited = vec![false; owners.len()];
    for (i, owner) in owners.iter().enumerate() {
        if visited[i] {
            continue;
        }
        if let Some(g) = owner {
            if let Some((l, r)) = partners[i] {
                buckets[*g].extend([l, r]);
                visited[l] = true;
                visited[r] = true;
            } else {
                buckets[*g].push(i);
            }
        }
    }
    let mut out = Vec::with_capacity(owners.len());
    for (i, owner) in owners.iter().enumerate() {
        match owner {
            Some(g) => out.append(&mut buckets[*g]),
            None => out.push(i),
        }
    }
    out
}

fn decide(action: &str, mut req: Input) -> Result<Value> {
    let n = req.tabs.len();
    if n == 0 || n > MAX_TABS || req.groups.len() > LIMIT || req.selected.len() > n {
        return Err(INVALID);
    }
    let pinned: Vec<_> = req.tabs.iter().map(|t| t.pinned).collect();
    let mut partners = vec![None; n];
    for pair in &req.splits {
        let (l, r) = (pair.left as usize, pair.right as usize);
        if !pair.valid() || l >= n || r >= n || partners[l].is_some() || partners[r].is_some() {
            return Err(INVALID);
        }
        partners[l] = Some((l, r));
        partners[r] = Some((l, r));
    }
    let mut owners = vec![None; n];
    for (i, g) in req.groups.iter().enumerate() {
        if !g.valid() || g.slots.len() > n {
            return Err(INVALID);
        }
        for &j in &g.slots {
            let j = j as usize;
            if j >= n || owners[j].is_some() {
                return Err(INVALID);
            }
            if !pinned[j] {
                owners[j] = Some(i);
            }
        }
    }
    share_pairs(&req.splits, &pinned, &mut owners);
    let mut selected = HashSet::new();
    let changing_members = matches!(action, "new" | "add" | "remove");
    for j in req.selected.into_iter().filter(|_| changing_members) {
        if j >= n {
            return Err(INVALID);
        }
        if pinned[j] {
            return Err("Unpin the tab before grouping it");
        }
        if let Some((l, r)) = partners[j] {
            if pinned[l] || pinned[r] {
                return Err("Unpin both sides of this split first");
            }
            selected.extend([l, r]);
        } else {
            selected.insert(j);
        }
    }
    let groups = &mut req.groups;
    let group = req.group.filter(|i| *i < groups.len());
    let mut created = 0;
    match action {
        "refresh" => {}
        "new" | "add" | "remove" => {
            if selected.is_empty() {
                return Err("Choose one or more tabs");
            }
            let target = match action {
                "new" => Some(new_group(
                    groups,
                    label(req.name.as_deref().ok_or(INVALID)?)?,
                    req.color,
                )?),
                "add" => Some(group.ok_or(INVALID)?),
                _ => None,
            };
            for slot in selected {
                owners[slot] = target;
            }
            if let Some(g) = target {
                groups[g].folded = false;
            }
        }
        "edit" => {
            let g = &mut groups[group.ok_or(INVALID)?];
            if let Some(name) = req.name {
                g.name = label(&name)?;
            }
            if let Some(c) = req.color {
                if c >= COLORS {
                    return Err(INVALID);
                }
                g.color = c;
            }
        }
        "fold" => {
            let g = &mut groups[group.ok_or(INVALID)?];
            g.folded = !g.folded;
        }
        "expand" => {
            for g in groups.iter_mut() {
                g.folded = false;
            }
        }
        "ungroup" => {
            let discard = group.ok_or(INVALID)?;
            for owner in &mut owners {
                if *owner == Some(discard) {
                    *owner = None;
                }
            }
        }
        "sites" => {
            let mut buckets: Vec<(String, Vec<usize>)> = vec![];
            let mut indices = HashMap::<String, usize>::new();
            for (i, tab) in req.tabs.iter().enumerate() {
                if tab.pinned || owners[i].is_some() || partners[i].is_some() {
                    continue;
                }
                let Some(host) = host(&tab.origin) else { continue };
                let index = *indices.entry(host.clone()).or_insert_with(|| {
                    buckets.push((host, vec![]));
                    buckets.len() - 1
                });
                buckets[index].1.push(i);
            }
            for (host, ids) in buckets {
                if ids.len() < 2 || groups.len() >= LIMIT {
                    continue;
                }
                let name = if host.len() > 40 {
                    format!("{}…", host.chars().take(39).collect::<String>())
                } else {
                    host
                };
                let g = new_group(groups, label(&name)?, None)?;
                for id in ids {
                    owners[id] = Some(g);
                }
                created += 1;
            }
        }
        _ => return Err(INVALID),
    }
    let order = grouped_order(&owners, groups, &partners);
    let sets = collect(groups, &owners);
    Ok(json!({"ok":true,"order":order,"groups":sets,"created":created}))
}

pub(crate) fn handle(method: &str, data: &str) -> String {
    let result = if data.len() > 2 * 1024 * 1024 {
        Err(INVALID)
    } else {
        serde_json::from_str::<Input>(data)
            .map_err(|_| INVALID)
            .and_then(|input| decide(method, input))
    };
    result
        .unwrap_or_else(|message| json!({"ok":false,"message":message}))
        .to_string()
}

#[cfg(test)]
mod tests {
    use super::*;
    fn base() -> Value {
        json!({"tabs":[
            {"pinned":true,"origin":"https://docs.test"},
            {"pinned":false,"origin":"https://docs.test"},
            {"pinned":false,"origin":"https://voice.test"},
            {"pinned":false,"origin":"https://work.test"},
            {"pinned":false,"origin":"https://mail.test"},
            {"pinned":false,"origin":"https://www.docs.test"},
            {"pinned":false,"origin":"https://voice.test"},
            {"pinned":false,"origin":"file:///tmp/voice.test"}
        ],"splits":[{"left":4,"right":3,"ratio":610}]})
    }
    fn run(method: &str, p: &Value) -> Value {
        serde_json::from_str(&handle(method, &p.to_string())).unwrap()
    }
    #[test]
    fn grouping_keeps_pins_first_and_treats_the_two_sides_of_a_split_as_one() {
        let mut p = base();
        p["name"] = json!("  Books  ");
        p["selected"] = json!([5, 1, 3]);
        let result = run("new", &p);
        assert_eq!(
            result["groups"][0],
            json!({"name":"Books","color":0,"slots":[1,3,4,5],"folded":false})
        );
        assert_eq!(result["order"], json!([0, 1, 4, 3, 5, 2, 6, 7]));
        p["groups"] = result["groups"].clone();
        p["selected"] = json!([4]);
        let removed = run("remove", &p);
        assert_eq!(removed["groups"][0]["slots"], json!([1, 5]));
        p["group"] = json!(0);
        let folded = run("fold", &p);
        assert_eq!(folded["groups"][0]["folded"], true);
        p["groups"] = folded["groups"].clone();
        assert_eq!(run("expand", &p)["groups"][0]["folded"], false);
        assert_eq!(run("ungroup", &p)["groups"], json!([]));
        p["color"] = json!(3);
        p["name"] = json!("Field guides");
        let edited = run("edit", &p);
        assert_eq!(edited["groups"][0]["color"], 3);
        assert_eq!(edited["groups"][0]["name"], "Field guides");
        p["tabs"][3]["pinned"] = json!(true);
        assert_eq!(run("refresh", &p)["groups"][0]["slots"], json!([1, 5]));
        assert_eq!(run("add", &p)["ok"], false);
    }
    #[test]
    fn by_site_preserves_explicit_groups_and_skips_pins_splits_and_singletons() {
        let mut p = base();
        let grouped = run("sites", &p);
        assert_eq!(grouped["created"], 2);
        assert_eq!(grouped["order"], json!([0, 1, 5, 2, 6, 3, 4, 7]));
        assert_eq!(grouped["groups"][0]["name"], "docs.test");
        assert_eq!(grouped["groups"][1]["color"], 1);
        p["groups"] = grouped["groups"].clone();
        let again = run("sites", &p);
        assert_eq!(again["created"], 0);
        assert_eq!(again["groups"], p["groups"]);
        p["selected"] = json!([2, 6]);
        p["group"] = json!(0);
        let merged = run("add", &p);
        assert_eq!(merged["groups"].as_array().unwrap().len(), 1);
        assert_eq!(merged["order"], json!([0, 1, 2, 5, 6, 3, 4, 7]));
    }
    #[test]
    fn reject_invalid_labels_stale_or_overlapping_members_and_unknown_actions() {
        let mut p = base();
        p["selected"] = json!([1]);
        for s in [
            "",
            "\n",
            " \u{202e}def",
            "a\tb",
            "x\u{200b}y",
            "larger than the forty character user label budget",
        ] {
            p["name"] = json!(s);
            assert_eq!(run("new", &p)["ok"], false, "{s}");
        }
        p["name"] = json!("Good");
        for i in [0, 8, 1892] {
            p["selected"] = json!([i]);
            assert_eq!(run("new", &p)["ok"], false);
        }
        p["selected"] = json!([1]);
        assert_eq!(run("add", &p)["ok"], false);
        assert_eq!(run("send", &p)["ok"], false);
        let g = run("new", &p)["groups"][0].clone();
        p["groups"] = json!([g, g]);
        assert_eq!(run("refresh", &p)["ok"], false);
    }
    #[test]
    fn low_cost_stable_order_for_a_large_mixed_window() {
        let n = 2000;
        let tabs = vec![json!({"pinned":false}); n];
        let groups: Vec<_> = (0..50)
            .map(|i| {
                json!({"name":format!("Group {i}"),"color":i%7,
            "slots":(i..n).step_by(50).collect::<Vec<_>>()})
            })
            .collect();
        let grouped = run("refresh", &json!({"tabs":tabs,"groups":groups}));
        let order = grouped["order"].as_array().unwrap();
        assert_eq!(order.len(), n);
        for (i, item) in order.iter().enumerate() {
            assert_eq!(item, i / 40 + i % 40 * 50);
        }
    }
}
