/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Convert recognition boxes into editable text. Pixels never enter the
// profile. Only an explicit Save to Notes persists the reviewed text.
use super::Source;
use crate::{compare::quote, notes, storage::Store};
use serde::Deserialize;
use serde_json::{Value, json};

const LIMIT: usize = 24 * 1024;
const MAX_BOXES: usize = 256;

#[derive(Deserialize)]
struct Report {
    source: Source,
    width: u32,
    height: u32,
    parts: Vec<Part>,
    partial: bool,
}

#[derive(Deserialize)]
struct Part {
    text: String,
    confidence: f64,
    // Bounding rectangle measured from top left, in the selected bitmap.
    rect: [f64; 4],
}

fn safe(text: &str) -> String {
    text.chars()
        .filter(|&ch| {
            (!ch.is_control() || matches!(ch, '\t' | '\n'))
                && !matches!(ch, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}' | '\u{feff}')
        })
        .collect()
}

impl Part {
    fn valid(&self, width: u32, height: u32) -> bool {
        let [left, top, w, h] = self.rect;
        (0.0..=1.0).contains(&self.confidence)
            && w >= 1.0
            && h >= 1.0
            && left >= 0.0
            && top >= 0.0
            && left + w <= f64::from(width) + 1.0
            && top + h <= f64::from(height) + 1.0
            && self.text.len() <= 4096
    }
    fn center(&self) -> f64 {
        self.rect[1] + self.rect[3] / 2.0
    }
    fn right(&self) -> f64 {
        self.rect[0] + self.rect[2]
    }
    fn bottom(&self) -> f64 {
        self.rect[1] + self.rect[3]
    }
}

pub(super) fn read(data: &str) -> Option<Value> {
    let report: Report = serde_json::from_str(data).ok()?;
    let checked = report.source.check()?;
    let host = checked["host"].as_str()?;
    if report.parts.len() > MAX_BOXES
        || report.width == 0
        || report.height == 0
        || u64::from(report.height) * u64::from(report.width) > 4 * 1024 * 1024
    {
        return None;
    }
    let mut parts = Vec::new();
    for mut part in report.parts {
        if !part.valid(report.width, report.height) {
            return None;
        }
        part.text = safe(&part.text).split_whitespace().collect::<Vec<_>>().join(" ");
        if !part.text.is_empty() {
            parts.push(part);
        }
    }
    parts.sort_by(|a, b| a.center().total_cmp(&b.center()));
    let mut rows: Vec<Vec<Part>> = Vec::new();
    for part in parts {
        if let Some(row) = rows.last_mut()
            && (row[0].center() - part.center()).abs() < 0.55 * row[0].rect[3].min(part.rect[3])
        {
            row.push(part);
        } else {
            rows.push(vec![part]);
        }
    }

    let mut text = String::new();
    let mut units = 0usize;
    let mut previous: Option<(f64, f64)> = None;
    let mut boxes = Vec::new();
    let mut partial = report.partial;
    let mut uncertain = 0;
    let mut lines = 0usize;
    'rows: for mut row in rows {
        row.sort_by(|a, b| a.rect[0].total_cmp(&b.rect[0]));
        let first = &row[0];
        let mut gap = if let Some((bottom, h)) = previous {
            if first.rect[1] - bottom > 0.95 * h.max(first.rect[3]) {
                "\n\n"
            } else {
                "\n"
            }
        } else {
            ""
        };
        previous = Some((row.iter().map(Part::bottom).fold(0., f64::max), first.rect[3]));
        let mut last_right = None;
        for part in row {
            if let Some(end) = last_right {
                gap = if part.rect[0] - end > 1.4 * part.rect[3] {
                    "\t"
                } else {
                    " "
                };
            }
            if text.len() + gap.len() + part.text.len() > LIMIT {
                partial = true;
                break 'rows;
            }
            if last_right.is_none() {
                lines += 1;
            }
            last_right = Some(part.right());
            text.push_str(gap);
            units += gap.len();
            let length = part.text.encode_utf16().count();
            let check = part.confidence < 0.45;
            uncertain += usize::from(check);
            boxes.push(json!({"rect":part.rect,"start":units,"length":length,"review":check}));
            text.push_str(&part.text);
            units += length;
        }
    }
    Some(json!({"text":text,"boxes":boxes,"lines":lines,"host":host,"uncertain":uncertain,"partial":partial}))
}

pub(super) fn note(store: &Store, data: &str) -> Option<Value> {
    let p: Value = serde_json::from_str(data).ok()?;
    let source = serde_json::from_value::<Source>(p["source"].clone()).ok()?;
    let result = source.check()?;
    let host = result["host"].as_str()?;
    let raw = p["text"].as_str()?.trim();
    if raw.is_empty() || raw.len() > LIMIT || safe(raw) != raw {
        return None;
    }
    let markdown = format!("> {}", quote(&raw.replace('\t', "    ")));
    let note = notes::call(
        store,
        "create",
        &json!({"title":format!("Text from {host}"),"markdown":markdown}),
    )
    .ok()?;
    Some(json!({"id":note["doc"]["id"].as_str()?}))
}

#[cfg(test)]
mod tests {
    use super::*;
    fn source() -> Value {
        let url = "https://seals.test/guide";
        json!({"private":false,"url":url,"capture":false,"active":0,"title":"Field work","document":{"sensitive":false,"url":url}})
    }
    fn report() -> Value {
        json!({"source":source(),"width":720,"height":450,"partial":false,
          "parts":[
            {"text":"West pier","confidence":0.4,"rect":[22,73,125,18]},
            {"text":"15:30","confidence":0.9,"rect":[312,72,48,20]},
            {"text":"🌊 Tides","confidence":0.9,"rect":[20,18,112,30]},
            {"text":"Sailings","confidence":0.7,"rect":[22,98,78,18]},
            {"text":"every  \u{202e}hour","confidence":0.7,"rect":[110,97,128,20]}]})
    }
    #[test]
    fn reconstructs_rows_gaps_columns_and_utf16_box_positions() {
        let x = read(&report().to_string()).unwrap();
        assert_eq!(x["text"], "🌊 Tides\nWest pier\t15:30\nSailings every hour");
        assert_eq!(x["lines"], 3);
        assert_eq!(x["boxes"][1]["start"], 9);
        assert_eq!(x["uncertain"], 1);
        assert_eq!(x["host"], "seals.test");
        let mut second = report();
        second["parts"][2]["rect"] = json!([20, 1, 112, 14]);
        assert!(
            read(&second.to_string()).unwrap()["text"]
                .as_str()
                .unwrap()
                .contains("\n\n")
        );
    }

    #[test]
    fn refuses_bad_geometry_stale_documents_and_capture() {
        for flag in ["private", "capture"] {
            let mut r = report();
            r["source"][flag] = json!(true);
            assert!(read(&r.to_string()).is_none());
        }
        let mut r = report();
        r["source"]["document"]["url"] = json!("https://seals.test/different");
        assert!(read(&r.to_string()).is_none());
        for rect in [json!([600, 50, 180, 40]), json!([2, -3, 20, 20]), json!([1, 1, 0, 20])] {
            let mut r = report();
            r["parts"][0]["rect"] = rect;
            assert!(read(&r.to_string()).is_none());
        }
        let mut r = report();
        r["parts"] = json!(vec![r["parts"][0].clone(); 257]);
        assert!(read(&r.to_string()).is_none());
    }
}
