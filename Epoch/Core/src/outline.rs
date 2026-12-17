/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Native outline menu policy and volatile reading marks. Only explicit
//! outline requests bring heading text out of the web content process.

use crate::page_context;
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::{HashSet, VecDeque};

const LIMIT: usize = 1000;
const MAX_OFFSET: i32 = 34_000_000;

#[derive(Default)]
pub(crate) struct Marks(VecDeque<(String, i32)>);

#[derive(Deserialize)]
struct Report {
    url: String,
    doc: i64,
    y: i32,
    viewport: i32,
    #[serde(default)]
    headings: Vec<Heading>,
}

#[derive(Deserialize)]
struct Heading {
    id: i64,
    text: String,
    level: usize,
    top: i32,
}

fn label(raw: &str) -> String {
    let clean = raw.split_whitespace().collect::<Vec<_>>().join(" ");
    let mut chars = clean
        .chars()
        .filter(|&c| !c.is_control() && !matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'));
    let mut result = chars.by_ref().take(80).collect::<String>();
    if chars.next().is_some() {
        result.push('…');
    }
    result
}

fn key(raw: &str) -> Option<String> {
    let mut url = page_context::restorable(raw)?;
    url.set_fragment(None);
    Some(url.into())
}

impl Marks {
    fn remember(&mut self, url: String, y: i32) {
        if !(96..MAX_OFFSET).contains(&y) {
            return;
        }
        if self
            .0
            .front()
            .is_some_and(|(address, level)| address == &url && *level == y)
        {
            return;
        }
        self.0.retain(|(address, _)| address != &url);
        self.0.push_front((url, y));
        self.0.truncate(LIMIT);
    }

    fn menu(&self, page: &Report, url: &str) -> Value {
        let saved = self.0.iter().find(|(address, _)| address == url).map(|p| p.1);
        let mut ids = HashSet::new();
        let items: Vec<_> = page
            .headings
            .iter()
            .filter(|h| {
                (1..=3).contains(&h.level)
                    && h.id > 0
                    && h.text.len() <= 1200
                    && (-MAX_OFFSET..MAX_OFFSET).contains(&h.top)
            })
            .filter_map(|h| {
                let text = label(&h.text);
                (!text.is_empty() && ids.insert(h.id)).then_some((h, text))
            })
            .collect();
        let section = |offset: i32| {
            items
                .iter()
                .filter(|(h, _)| h.top <= offset + 12)
                .max_by_key(|(h, _)| h.top)
                .map(|(h, _)| h.id)
        };
        let marked = saved.and_then(section);
        let current = section(page.y);
        let mut rows = vec![];
        if let Some(top) = saved
            && top.abs_diff(page.y) > (page.viewport.max(240) as u32 / 5)
        {
            let action = json!({"doc":page.doc,"url":page.url,"top":top});
            rows.push(json!({"label":"Where you stopped","resume":true,"command":action.to_string()}));
        }
        if items.len() >= 2 {
            let base = items.iter().map(|(h, _)| h.level).min().unwrap_or(1);
            for (h, text) in items {
                let action = json!({"doc":page.doc,"url":page.url,"id":h.id,"text":h.text});
                rows.push(json!({"label":text, "depth":h.level-base, "marked":marked==Some(h.id),
                    "here":current==Some(h.id), "command":action.to_string()}));
            }
        }
        Value::Array(rows)
    }

    pub(crate) fn handle(&mut self, method: &str, input: &str) -> Option<String> {
        if method == "clear" {
            self.0.clear();
            return Some("null".into());
        }
        if input.len() > 192 * 1024 {
            return None;
        }
        let report: Report = serde_json::from_str(input).ok()?;
        if report.doc <= 0 || report.headings.len() > 60 || !(0..MAX_OFFSET).contains(&report.y) {
            return None;
        }
        let url = key(&report.url)?;
        match method {
            "mark" => {
                self.remember(url, report.y);
                Some("null".into())
            }
            "menu" => Some(self.menu(&report, &url).to_string()),
            _ => None,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn report() -> Value {
        json!({"url":"https://guide.test/shore","doc":34,"y":0,"viewport":800,"headings":[
            {"id":41,"level":1,"text":"Coast","top":0},
            {"id":67,"level":2,"text":"   Shells\n and   rocks  ","top":650},
            {"id":82,"level":3,"text":"Low tide","top":1600}]})
    }
    fn menu(t: &mut Marks, p: &Value) -> Value {
        serde_json::from_str(&t.handle("menu", &p.to_string()).unwrap()).unwrap()
    }
    #[test]
    fn bookmarks_by_address_and_checks_the_raw_heading_on_the_same_document() {
        let mut marks = Marks::default();
        let mut p = report();
        p["url"] = json!("https://guide.test/shore#tide");
        p["y"] = json!(1234);
        marks.handle("mark", &p.to_string()).unwrap();
        assert_eq!(menu(&mut marks, &p).as_array().unwrap().len(), 3);
        let rows = menu(&mut marks, &report());
        assert_eq!(rows[0]["label"], "Where you stopped");
        let goto: Value = serde_json::from_str(rows[0]["command"].as_str().unwrap()).unwrap();
        assert_eq!(goto["top"], 1234);
        assert_eq!(rows[2]["marked"], true);
        assert_eq!(rows[2]["label"], "Shells and rocks");
        assert_eq!(rows[3]["depth"], 2);
        let goto: Value = serde_json::from_str(rows[2]["command"].as_str().unwrap()).unwrap();
        assert_eq!(goto["text"], p["headings"][1]["text"]);
        assert_eq!(goto["doc"], 34);
        assert_eq!(goto["id"], 67);
        marks.handle("clear", "{}").unwrap();
        assert_eq!(menu(&mut marks, &report()).as_array().unwrap().len(), 3);
    }

    #[test]
    fn missing_hidden_or_invalid_targets_are_not_offered() {
        let mut marks = Marks::default();
        let mut p = report();
        p["headings"][2]["id"] = json!(67);
        p["headings"][1]["text"] = json!("\n ");
        p["headings"][2]["level"] = json!(8);
        assert_eq!(menu(&mut marks, &p), json!([]));
        p["y"] = json!(400);
        for url in [
            "file:///tmp/book",
            "https://guide.test/?token=private",
            "https://name:pass@guide.test/",
        ] {
            p["url"] = json!(url);
            assert!(marks.handle("mark", &p.to_string()).is_none());
        }
        assert!(marks.0.is_empty());
    }

    #[test]
    fn marks_remain_bounded_when_revisiting_pages() {
        let mut marks = Marks::default();
        for n in 0..=LIMIT {
            marks.remember(format!("https://example.test/{n}"), 111);
        }
        marks.remember("https://example.test/1".into(), 502);
        assert_eq!(marks.0.len(), LIMIT);
        assert_eq!(marks.0[0].1, 502);
        assert!(!marks.0.iter().any(|(url, _)| url == "https://example.test/0"));
    }
}
