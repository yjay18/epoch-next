/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Persist only the relationships between Ladybird session tabs. The existing
//! Sessions database owns the rows, launch policy, URLs and their lifetime.
//! A tab ID is a database key, never a renderer ID, address or strip index.

use crate::groups::{self, Group};
use crate::split::{self, Pair};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashMap;

mod batch;

const MAX_TABS: usize = 2048;
const MAX_RECORD: usize = 160 * 1024;

#[derive(Clone, Deserialize)]
struct Tab {
    id: u64,
    pinned: bool,
    web: bool,
}

#[derive(Clone, Deserialize)]
struct Window {
    private: bool,
    tabs: Vec<Tab>,
    #[serde(default)]
    splits: Vec<Pair>,
    #[serde(default)]
    groups: Vec<Group>,
    #[serde(default)]
    record: String,
    #[serde(default)]
    space: Option<String>,
}

#[derive(Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct Record {
    version: u8,
    splits: Vec<Pair>,
    groups: Vec<Group>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    space: Option<String>,
}

// Keep only an opaque revision. A stale record must not reopen an old
// snapshot, relabel the window or force a saved page into a renderer.
fn revision(value: &str) -> bool {
    value.len() == 32 && value.bytes().all(|b| b.is_ascii_hexdigit())
}

impl Window {
    fn slots(&self) -> Option<HashMap<u64, u64>> {
        if self.private || self.tabs.len() > MAX_TABS {
            return None;
        }
        let mut slots = HashMap::with_capacity(self.tabs.len());
        for (index, tab) in self.tabs.iter().enumerate() {
            if tab.id == 0 || tab.id > i64::MAX as u64 || slots.insert(tab.id, index as u64).is_some() {
                return None;
            }
        }
        Some(slots)
    }

    fn save(self) -> Option<Value> {
        let ids = self.slots()?.into_iter().map(|(id, slot)| (slot, id)).collect();
        let indices = (0..self.tabs.len() as u64).map(|i| (i, i)).collect();
        let splits = split::remap(&self.splits, &indices);
        // Closing, moving or pinning a tab can race a coalesced save.
        let pins: Vec<_> = self.tabs.iter().map(|t| t.pinned).collect();
        let mut groups = groups::remap(&self.groups, &indices, &pins, &splits);
        let space = self.space.filter(|s| revision(s));
        if groups.is_empty() && splits.is_empty() && space.is_none() {
            return Some(json!({"record":""}));
        }
        for group in &mut groups {
            for slot in &mut group.slots {
                *slot = self.tabs[*slot as usize].id;
            }
        }
        let record = Record {
            version: 1,
            splits: split::remap(&splits, &ids),
            groups,
            space,
        };
        let text = serde_json::to_string(&record).ok()?;
        (text.len() <= MAX_RECORD).then(|| json!({"record":text}))
    }

    fn restore(self) -> Option<Value> {
        let slots = self.slots()?;
        if self.record.len() > MAX_RECORD {
            return None;
        }
        let record: Record = serde_json::from_str(&self.record).ok()?;
        if record.version != 1 {
            return None;
        }
        // Some tabs may be absent, have been pinned since the last write, or
        // have a new document that can no longer be shown in split view.
        let mut splits = split::remap(&record.splits, &slots);
        splits.retain(|p| self.tabs[p.left as usize].web && self.tabs[p.right as usize].web);
        let pins: Vec<_> = self.tabs.iter().map(|t| t.pinned).collect();
        let groups = groups::remap(&record.groups, &slots, &pins, &splits);
        let mut reply = json!({"splits":splits,"groups":groups});
        if let Some(revision) = record.space.filter(|s| revision(s)) {
            reply["space"] = json!(revision);
        }
        Some(reply)
    }
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 1024 * 1024 {
        return None;
    }
    if matches!(method, "archive" | "reopen") {
        return batch::plan(method, data).map(|v| v.to_string());
    }
    let input: Window = serde_json::from_str(data).ok()?;
    match method {
        "save" => input.save(),
        "restore" => input.restore(),
        _ => None,
    }
    .map(|v| v.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tab(id: u64) -> Value {
        json!({"id":id,"pinned":false,"web":true,"title":"Do not copy this","url":"https://example.test/a"})
    }
    fn window() -> Value {
        json!({"private":false,"tabs":[tab(3),tab(77),tab(9007199254740993),tab(2)],
            "groups":[{"name":"Harbour","color":2,"folded":true,"slots":[0,1]}],
            "splits":[{"left":1,"right":0,"ratio":635},{"left":2,"right":3,"ratio":338}]})
    }
    fn save(input: &Value) -> Value {
        serde_json::from_str::<Value>(&handle("save", &input.to_string()).unwrap()).unwrap()["record"].clone()
    }
    fn restore(record: &Value, tabs: Value) -> Value {
        let data = json!({"record":record,"private":false,"tabs":tabs});
        serde_json::from_str(&handle("restore", &data.to_string()).unwrap()).unwrap()
    }

    #[test]
    fn reorder_and_relaunch_keep_the_same_session_tabs_not_their_old_positions() {
        let record = save(&window());
        let text = record.as_str().unwrap();
        assert!(!text.contains("example") && !text.contains("copy") && !text.contains("pinned"));
        let layout = restore(&record, json!([tab(2), tab(3), tab(9007199254740993), tab(77)]));
        assert_eq!(
            layout["splits"],
            json!([{"left":3,"right":1,"ratio":635},{"left":2,"right":0,"ratio":338}])
        );
        assert_eq!(
            layout["groups"],
            json!([{"name":"Harbour","color":2,"folded":true,"slots":[1,3]}])
        );
        let layout = restore(&record, json!([tab(2), tab(77), tab(5), tab(9007199254740993)]));
        assert_eq!(layout["splits"], json!([{"left":3,"right":0,"ratio":338}]));
        assert_eq!(layout["groups"][0]["slots"], json!([1]));
    }

    #[test]
    fn changed_tabs_cannot_restore_an_ineligible_pair_or_a_group_on_a_pin() {
        let record = save(&window());
        let mut tabs = window()["tabs"].take();
        tabs[0]["pinned"] = json!(true);
        tabs[1]["web"] = json!(false);
        tabs[2]["web"] = json!(false);
        let layout = restore(&record, tabs);
        assert_eq!(layout["splits"], json!([]));
        assert_eq!(layout["groups"][0]["slots"], json!([1]));
        assert_eq!(
            restore(&record, json!([tab(103), tab(140)])),
            json!({"groups":[],"splits":[]})
        );
        assert_eq!(save(&json!({"private":false,"tabs":[tab(5)]})), "");
    }

    #[test]
    fn a_space_needs_no_split_or_group_and_stores_only_an_opaque_revision() {
        let id = uuid::Uuid::new_v4().simple().to_string();
        let mut input = json!({"private":false,"tabs":[tab(3)],"space":id,"name":"Do not copy this"});
        let record = save(&input);
        assert!(!record.to_string().contains("Do not copy"));
        assert_eq!(restore(&record, input["tabs"].clone())["space"], id);
        input["space"] = json!("https://example.test/a");
        assert_eq!(save(&input), "");
        let legacy = json!(r#"{"version":1,"splits":[],"groups":[]}"#);
        assert!(restore(&legacy, input["tabs"].clone())["space"].is_null());
    }

    #[test]
    fn no_private_windows_invalid_ids_or_unsupported_versions() {
        let mut p = window();
        p["record"] = save(&p);
        p["private"] = json!(true);
        for method in ["save", "restore"] {
            assert!(handle(method, &p.to_string()).is_none());
        }
        p["private"] = json!(false);
        for record in [
            "{",
            r#"{"version":2,"groups":[],"splits":[]}"#,
            &" ".repeat(MAX_RECORD + 1),
        ] {
            p["record"] = json!(record);
            assert!(handle("restore", &p.to_string()).is_none());
        }
        for bad in [0, 77, u64::MAX] {
            p["tabs"][0]["id"] = json!(bad);
            assert!(handle("save", &p.to_string()).is_none());
        }
    }
}
