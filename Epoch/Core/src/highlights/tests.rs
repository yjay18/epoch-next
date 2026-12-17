/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;

struct Profile(Store);
impl Profile {
    fn new() -> Self {
        Self(Store::new(
            std::env::temp_dir().join(format!("epoch-marks-{}", Uuid::new_v4())),
        ))
    }
}
impl Drop for Profile {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0.root());
    }
}

fn nodes() -> Value {
    json!([
        {"id":5,"text":"First the tide came in very quickly.","space":true},
        {"id":7,"text":"🌊  Then the   tide ","space":true},
        {"id":9,"text":"came","space":false},
        {"id":10,"text":"\n\tin   slowly over the stones.","space":false}
    ])
}
fn project(p: Value) -> Option<Value> {
    locator::project(&serde_json::to_vec(&p).unwrap())
}
fn selection() -> Value {
    let report = project(json!({"nodes":nodes(),"selection":[7,9,10,4]})).unwrap();
    json!({"private":false,"url":"https://seals.harbour.test/post?day=1#dawn",
        "title":"Observations","quote":"the tide came in","anchor":report["anchor"]})
}

#[test]
fn restores_the_right_occurrence_across_nodes_markup_unicode_and_spaces() {
    let profile = Profile::new();
    let mut list = Highlights::default();
    let mut p = selection();
    let entry = list.call(&profile.0, "add", &p).unwrap();
    assert!(entry["id"].is_string());
    assert_eq!(list.call(&profile.0, "add", &p).unwrap()["duplicate"], true);
    let raw = fs::read_to_string(profile.0.root().join(FILE)).unwrap();
    for term in ["tide", "harbour", "Observations", "stones", "Then", "post?day"] {
        assert!(!raw.contains(term));
    }
    let mut reopened = Highlights::default();
    p["url"] = json!("https://seals.harbour.test/post?day=1#later");
    let plan = reopened.call(&profile.0, "plan", &p).unwrap();
    assert_eq!(plan["marks"].as_array().unwrap().len(), 1);
    let report = project(json!({"nodes":nodes(),"marks":plan["marks"]})).unwrap();
    assert_eq!(
        report["matched"][0]["spans"],
        json!([[7, 9, 20], [9, 0, 4], [10, 0, 4]])
    );
    let changed = json!([{"id":11,"space":true,"text":"Extra preface. First the tide came in very quickly. 🌊 Then the tide came in slowly over the stones."}]);
    let second = project(json!({"nodes":changed,"marks":plan["marks"]})).unwrap();
    let position = changed[0]["text"]
        .as_str()
        .unwrap()
        .split("Then ")
        .next()
        .unwrap()
        .encode_utf16()
        .count()
        + 5;
    assert_eq!(second["matched"][0]["spans"], json!([[11, position, position + 16]]));
    p["id"] = entry["id"].clone();
    reopened.call(&profile.0, "remove", &p).unwrap();
    assert!(!profile.0.root().join(FILE).exists());
}

#[test]
fn ambiguous_missing_and_malformed_passages_never_move_to_the_first_hit() {
    let p = selection();
    let text = "the tide came in";
    let marks = json!([{"id":"a".repeat(32),"anchor":p["anchor"]}]);
    for s in [
        "a lost passage".into(),
        format!("Now {text} again. And {text} again."),
        format!("{text} ").repeat(130),
    ] {
        let r = project(json!({"nodes":[{"id":1,"text":s,"space":false}],"marks":marks})).unwrap();
        assert_eq!(r["matched"], json!([]));
    }
    for bad in [
        json!([7, 1, 7, 3]),
        json!([7, 8, 7, 8]),
        json!([7, 20000, 10, 4]),
        json!([9, 0, 7, 2]),
    ] {
        assert!(project(json!({"nodes":nodes(),"selection":bad})).is_none());
    }
    let long = json!([{"id":1,"text":"a".repeat(1001),"space":false}]);
    assert!(project(json!({"nodes":long,"selection":[1,0,1,1001]})).is_none());
    assert!(project(json!({"nodes":[{"id":2,"text":text,"space":true}],"marks":[{"anchor":{},"id":"a"}]})).is_none());
}

#[test]
fn stale_selection_signed_addresses_and_failed_writes_leave_no_phantom_marks() {
    let profile = Profile::new();
    let mut list = Highlights::default();
    for (field, value) in [
        ("private", json!(true)),
        ("url", json!("https://seals.test/?signature=credential")),
        ("url", json!("file:///user/personal")),
        ("url", json!("https://x.test/login")),
        ("quote", json!("the other direction")),
        ("anchor", json!({"digest":"00"})),
    ] {
        let mut p = selection();
        p[field] = value;
        assert!(list.call(&profile.0, "add", &p).is_err());
    }
    let p = selection();
    assert!(!profile.0.root().exists());
    fs::create_dir_all(profile.0.root().join(FILE)).unwrap();
    assert!(list.call(&profile.0, "add", &p).is_err());
    assert_eq!(list.call(&profile.0, "plan", &p).unwrap()["marks"], json!([]));
    fs::remove_dir(profile.0.root().join(FILE)).unwrap();
    list.call(&profile.0, "add", &p).unwrap();
    let mut other = p.clone();
    other["url"] = json!("https://seals.harbour.test/post?day=1#/second");
    assert_eq!(list.call(&profile.0, "plan", &other).unwrap()["marks"], json!([]));
    assert!(
        list.call(
            &profile.0,
            "remove",
            &json!({"url":p["url"],"private":false,"id":"made-up"})
        )
        .is_err()
    );
}

#[test]
fn history_deletion_covers_time_ranges_sites_and_individual_urls() {
    let profile = Profile::new();
    let mut list = Highlights::default();
    let mut rows = vec![];
    for (i, host) in ["a.x.ie", "b.x.ie", "x.ie", "otherx.ie", "b.uk"].iter().enumerate() {
        let p = json!({"at":i+1,"quote":"seal count","prefix":"The ","suffix":" was low",
            "url":format!("https://{host}/view")});
        rows.push(electron(&p).unwrap());
    }
    assert_eq!(list.import(&profile.0, &rows).unwrap(), 5);
    assert_eq!(list.import(&profile.0, &rows).unwrap(), 0);
    for (action, params, count) in [
        ("since", json!({"private":false,"since":5}), 4),
        ("page", json!({"private":false,"url":"https://b.x.ie/view#here"}), 3),
        ("site", json!({"private":false,"site":"x.ie"}), 1),
        ("since", json!({"private":false,"since":0}), 0),
    ] {
        list.call(&profile.0, action, &params).unwrap();
        assert_eq!(Highlights::default().load(&profile.0).unwrap().count(), count);
    }
    assert_eq!(fs::read_dir(profile.0.root()).unwrap().count(), 0);
}

#[test]
fn renderer_cost_at_the_visit_limit() {
    if std::env::var_os("EPOCH_MARKS_BENCH").is_none() {
        return;
    }
    let mut text = "Sea spray against the rocks. ".repeat(17000);
    let mut marks = vec![];
    for i in 1..=32 {
        let quote = format!("Cove number {i:02} on the coast. {}", "🚣".repeat(i));
        marks.push(json!({"id":format!("{i:032x}"),"anchor":Fingerprint::from_parts(&text,&quote,"")}));
        text.push_str(&quote);
        text.push(' ');
    }
    let input = serde_json::to_vec(&json!({"nodes":[{"id":1,"space":true,"text":text}],"marks":marks})).unwrap();
    let mut times = Vec::new();
    for _ in 0..15 {
        let now = std::time::Instant::now();
        let reply = locator::project(&input).unwrap();
        times.push(now.elapsed());
        assert_eq!(reply["matched"].as_array().unwrap().len(), 32);
    }
    times.sort();
    eprintln!(
        "{} bytes, 32 highlights, median {:?}, max {:?}",
        input.len(),
        times[7],
        times[14]
    );
}

#[test]
fn the_shared_scan_separates_short_utf8_prefixes_and_uses_all_32_slots() {
    let mut text = String::new();
    let mut marks = Vec::new();
    for index in 0..PER_PAGE {
        let term = match index {
            0 => "ß".to_owned(),
            1 => "δe".to_owned(),
            2 => "潮".to_owned(),
            3 => "🌊".to_owned(),
            4 => "⚓️".to_owned(),
            5 => "Q".to_owned(),
            _ => format!("The long pier at {index:02} on the east coast"),
        };
        let prefix = format!("Row {index}, ");
        text.push_str(&prefix);
        marks.push(json!({"id":format!("{index:032x}"),"anchor":Fingerprint::from_parts(&text, &term, ". ")}));
        text.push_str(&term);
        text.push_str(". ");
    }
    // Trip the occurrence cap on the one-byte mark without losing any
    // of the other 31, then restore it on the original text.
    let common = format!("{text}{}", "Q".repeat(64));
    let limited = project(json!({"nodes":[{"id":1,"text":common,"space":false}],"marks":marks})).unwrap();
    let visible = limited["matched"].as_array().unwrap();
    assert_eq!(visible.len(), PER_PAGE - 1);
    assert!(visible.iter().all(|m| m["id"] != marks[5]["id"]));
    let report = project(json!({"nodes":[{"id":1,"text":text,"space":false}],"marks":marks})).unwrap();
    let positions = report["matched"].as_array().unwrap();
    assert_eq!(positions.len(), PER_PAGE);
    assert_eq!(positions[31]["id"], format!("{:032x}", 31));
    for ((slot, position), mark) in positions.iter().enumerate().zip(marks) {
        let start = position["spans"][0][1].as_u64().unwrap() as usize;
        let end = position["spans"][0][2].as_u64().unwrap() as usize;
        let whole = text.encode_utf16().collect::<Vec<_>>();
        let candidate = String::from_utf16(&whole[start..end]).unwrap();
        assert_eq!(digest(&candidate), mark["anchor"]["digest"], "slot {slot}");
    }
}

#[test]
fn unmarked_urls_can_bypass_the_renderer() {
    let profile = Profile::new();
    let mut list = Highlights::default();
    let p = selection();
    let address = p["url"].as_str().unwrap();
    assert!(!list.contains(&profile.0, address));
    assert!(!profile.0.root().exists());
    list.call(&profile.0, "add", &p).unwrap();
    assert!(list.contains(&profile.0, address));
    assert!(list.contains(&profile.0, "https://seals.harbour.test/post?day=1#dusk"));
    assert!(!list.contains(&profile.0, "https://seals.harbour.test/post?day=2"));
    assert!(!list.contains(&profile.0, "file:///local"));
    list.call(&profile.0, "page", &p).unwrap();
    assert!(!list.contains(&profile.0, address));
}
