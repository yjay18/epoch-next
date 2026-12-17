/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Runs inside WebContent. No page text leaves on hover. At selection
//! and refresh we return just a single checked value, never a DOM dump.
use super::measure::{Locator, reading};
use super::sensitive::sensitive_detail;
use serde::Deserialize;
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::collections::HashSet;

#[derive(Deserialize)]
struct Node {
    id: u64,
    parent: u64,
    tag: String,
    text: String,
    rect: [i32; 4],
    key: String,
    region: String,
    path: String,
    anchor: String,
}

#[derive(Deserialize)]
#[serde(tag = "mode", rename_all = "lowercase", deny_unknown_fields)]
enum Request {
    Map,
    Choose { ticket: String },
    Check { locator: Locator },
}

#[derive(Deserialize)]
struct Report {
    request: Request,
    doc: u64,
    items: Vec<Node>,
}

struct Candidate {
    id: u64,
    parent: u64,
    locator: Locator,
    rect: [i32; 4],
    value: String,
}

fn hash(data: &str) -> String {
    if data.is_empty() {
        return String::new();
    }
    let bytes = Sha256::digest(data.as_bytes());
    format!(
        "{:032x}",
        u128::from_be_bytes(bytes[..16].try_into().unwrap_or_default())
    )
}

fn normalized(input: &str) -> String {
    input.split_whitespace().collect::<Vec<_>>().join(" ")
}

fn candidate(node: Node) -> Option<Candidate> {
    let [x, y, w, h] = node.rect;
    if w < 1 || h < 1 || w > 16384 || h > 4096 || x.unsigned_abs() > 34_000_000 || y.unsigned_abs() > 34_000_000 {
        return None;
    }
    let value = normalized(&node.text);
    let anchor = normalized(&node.anchor);
    if value.len() > 320
        || sensitive_detail(&value)
        || value.contains('@')
        || [&node.key, &node.region, &anchor]
            .iter()
            .any(|a| !a.is_empty() && sensitive_detail(a))
    {
        return None;
    }
    let units = reading(&value).map(|r| r.0);
    let locator = Locator {
        tag: node.tag,
        key: hash(&node.key),
        region: hash(&node.region),
        path: hash(&node.path),
        anchor: if anchor.chars().any(char::is_alphabetic) {
            hash(&anchor.to_lowercase())
        } else {
            String::new()
        },
        units,
    };
    locator.valid().then_some(Candidate {
        id: node.id,
        parent: node.parent,
        locator,
        rect: node.rect,
        value,
    })
}

impl Candidate {
    // Includes both geometry and text. A stale highlight can never silently
    // authorize reading a replacement element or a newly displayed value.
    fn ticket(&self, doc: u64) -> String {
        hash(&format!(
            "{doc}|{}|{:?}|{:?}|{}",
            self.id, self.rect, self.locator, self.value
        ))
    }

    fn expandable(&self) -> bool {
        self.locator
            .units
            .as_ref()
            .is_some_and(|units| !units.before.chars().any(char::is_alphabetic) && units.after.chars().count() <= 12)
    }

    fn score(&self, loc: &Locator) -> Option<u8> {
        let c = &self.locator;
        if c.tag != loc.tag || c.units != loc.units {
            return None;
        }
        let key = !loc.key.is_empty() && c.key == loc.key;
        let region = !loc.region.is_empty() && c.region == loc.region;
        let anchor = !loc.anchor.is_empty() && c.anchor == loc.anchor;
        let same_path = c.path == loc.path;
        if !key && !loc.key.is_empty() {
            if !c.key.is_empty() || !(region && anchor) {
                return None;
            }
        } else if !key && !loc.anchor.is_empty() && !anchor {
            return None;
        }
        if !key && !loc.region.is_empty() && !region {
            return None;
        }
        // Position can corroborate an otherwise weak parent match. Never
        // use it to settle multiple equal labels or duplicate IDs.
        if !(key || anchor || region && same_path) {
            return None;
        }
        Some(u8::from(key) * 4 + u8::from(region) * 2 + u8::from(anchor))
    }
}

fn best<'a>(items: &'a [Candidate], loc: &Locator) -> Option<&'a Candidate> {
    if !loc.valid() {
        return None;
    }
    let mut result = None;
    let mut highest = 0;
    for item in items {
        if let Some(score) = item.score(loc) {
            if score > highest {
                result = Some(item);
                highest = score;
            } else if score == highest {
                result = None;
            }
        }
    }
    result
}

pub(super) fn project(bytes: &[u8]) -> Option<Value> {
    let report: Report = serde_json::from_slice(bytes).ok()?;
    if report.items.len() > 4096 || report.doc == 0 {
        return None;
    }
    let mut items: Vec<_> = report.items.into_iter().filter_map(candidate).collect();
    // A number is often rendered one span per digit. Prefer the narrowest
    // enclosing measurement, including sign, currency and short unit.
    let parents = items
        .iter()
        .filter(|c| c.expandable())
        .map(|c| c.id)
        .collect::<HashSet<_>>();
    items.retain(|c| !parents.contains(&c.parent));
    match report.request {
        Request::Map => {
            items.sort_by_key(|c| i64::from(c.rect[2]) * i64::from(c.rect[3]));
            let boxes = items
                .iter()
                .take(1500)
                .map(|c| {
                    let [x, y, w, h] = c.rect;
                    json!([x, y, w, h, c.ticket(report.doc)])
                })
                .collect::<Vec<_>>();
            Some(json!({"boxes":boxes}))
        }
        Request::Choose { ticket } => {
            let selected = items.iter().find(|c| c.ticket(report.doc) == ticket)?;
            if best(&items, &selected.locator)?.id != selected.id {
                return None;
            }
            Some(json!({"value":selected.value,"locator":selected.locator}))
        }
        Request::Check { locator } => {
            let selected = best(&items, &locator)?;
            Some(json!({"value":selected.value}))
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn node(id: u64, text: &str, key: &str, label: &str) -> Value {
        json!({"id":id,"parent":0,"tag":"span","key":key,"region":"weather","anchor":label,
            "text":text,"path":format!("1/2/{id}"),"rect":[5,7,60,30]})
    }
    fn run(request: Value, items: Value) -> Value {
        let report = json!({"doc":45,"request":request,"items":items});
        project(&serde_json::to_vec(&report).unwrap()).unwrap_or_default()
    }

    #[test]
    fn only_boxes_before_selection_value_after_click_and_no_other_text() {
        let rows = json!([
            node(1, "19.3 °C", "current", "Harbour"),
            node(2, "Personal note", "", "Lighthouse"),
            node(3, "123456", "otp", "Login")
        ]);
        let map = run(json!({"mode":"map"}), rows.clone());
        assert_eq!(map["boxes"].as_array().unwrap().len(), 2);
        for omitted in ["Personal", "19.3", "current", "Harbour", "Login"] {
            assert!(!map.to_string().contains(omitted));
        }
        let choose = json!({"mode":"choose","ticket":map["boxes"][0][4]});
        let selected = run(choose.clone(), rows);
        assert_eq!(selected["value"], "19.3 °C");
        for omitted in ["Personal", "current", "Harbour"] {
            assert!(!selected.to_string().contains(omitted));
        }
        let check = json!({"mode":"check","locator":selected["locator"]});
        let next = json!([node(44, "20.4 °C", "current", "New label")]);
        assert!(run(choose, next.clone()).is_null());
        assert_eq!(run(check.clone(), next), json!({"value":"20.4 °C"}));
        assert!(run(check.clone(), json!([node(1, "20.4 °F", "current", "Harbour")])).is_null());
        assert!(run(check.clone(), json!([node(1, "21 °C", "wrong", "Harbour")])).is_null());
        assert_eq!(
            run(check.clone(), json!([node(44, "20 °C", "", "Harbour")])),
            json!({"value":"20 °C"})
        );
        assert!(
            run(
                check,
                json!([node(2, "21 °C", "", "Harbour"), node(1, "22 °C", "", "Harbour")])
            )
            .is_null()
        );
    }

    #[test]
    fn split_digits_and_pointer_transparent_children_produce_one_measurement() {
        let mut rows = json!([
            node(1, "9", "", "Level"),
            node(2, "2", "", "Level"),
            node(3, "€92.00", "price", "Level")
        ]);
        for i in [0, 1] {
            rows[i]["parent"] = json!(3);
        }
        let map = run(json!({"mode":"map"}), rows.clone());
        assert_eq!(map["boxes"].as_array().unwrap().len(), 1);
        assert_eq!(
            run(json!({"mode":"choose","ticket":map["boxes"][0][4]}), rows)["value"],
            "€92.00"
        );
    }
}
