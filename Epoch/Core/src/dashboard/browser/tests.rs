/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::super::Scene;
use super::*;
fn row(index: u64) -> Value {
    json!({"title":format!("Field notes {index}"),"identity":format!("tab-{index}"),"address":format!("https://www.jetty.test/path/{index}?filter=field#view"),"at":index*100000,"private":false})
}
#[test]
fn same_row_resolves_after_reordering_but_not_after_a_navigation_or_close() {
    let mut p = json!({"kind":"tabs","private":false,"rows":[row(1),row(3),row(2)]});
    p["rows"][2]["asleep"] = json!(true);
    let list = rows(&p, 600000).unwrap();
    assert_eq!(list["items"][0]["title"], "Field notes 3");
    assert_eq!(list["items"][1]["detail"], "Sleeping");
    assert!(!list.to_string().contains("/path/"));
    assert!(!list.to_string().contains("filter="));
    assert!(!list.to_string().contains("tab-"));
    p["key"] = list["items"][1]["key"].clone();
    assert_eq!(rows(&p, 600000).unwrap(), json!({"ok":true,"index":2}));
    p["rows"].as_array_mut().unwrap().swap(0, 2);
    assert_eq!(rows(&p, 600000).unwrap()["index"], 0);
    p["rows"][0]["address"] = json!("https://www.jetty.test/other");
    assert!(rows(&p, 600000).is_err());
    p["rows"][0] = row(2);
    p["kind"] = json!("recent");
    assert!(rows(&p, 600000).is_err());
    p["kind"] = json!("tabs");
    p["rows"][0]["identity"] = json!("another-tab");
    assert!(rows(&p, 600000).is_err());
    p["rows"].as_array_mut().unwrap().remove(0);
    assert!(rows(&p, 600000).is_err());
}

#[test]
fn no_private_sensitive_or_unbounded_lists() {
    let mut p = json!({"kind":"recent","private":false,"rows":[row(1),row(1),row(3),row(4),row(5),row(6),row(7)]});
    p["rows"][2]["address"] = json!("https://checkout.test/login");
    p["rows"][3]["private"] = json!(true);
    p["rows"][4]["address"] = json!("https://test.com/file?signature=hidden");
    p["rows"][5]["title"] = json!("https://www.jetty.test/choice?hidden=secret");
    p["rows"][6]["title"] = json!("West\u{202e} pier\n   lab");
    let list = rows(&p, 600000).unwrap();
    assert_eq!(list["items"].as_array().unwrap().len(), 3);
    assert_eq!(list["items"][0]["title"], "West pier lab");
    assert_eq!(list["items"][1]["title"], "jetty.test");
    assert!(!list["items"][2]["detail"].as_str().unwrap().is_empty());
    assert!(!list.to_string().contains("hidden"));
    p["private"] = json!(true);
    assert!(rows(&p, 600000).is_err());
    p["private"] = json!(false);
    p["rows"] = json!((0..512).map(row).collect::<Vec<_>>());
    assert_eq!(rows(&p, 600000).unwrap()["items"].as_array().unwrap().len(), TAKE);
    p["rows"].as_array_mut().unwrap().push(row(1));
    assert!(rows(&p, 600000).is_err());
    let mut b = Board::new("work", "Work", Scene::Coast);
    assert!(permit(&b, &p).is_err());
    b.widgets.push(Widget::Recent);
    assert!(permit(&b, &p).is_ok());
    p["kind"] = json!("arbitrary");
    assert!(permit(&b, &p).is_err() && rows(&p, 600000).is_err());
}

#[test]
fn local_visits_do_not_age_into_a_stale_minute_label() {
    let now = "2026-12-12T10:00:00[Europe/Lisbon]".parse::<Zoned>().unwrap();
    let summertime = "2026-07-12T09:00:00Z".parse::<Timestamp>().unwrap().as_millisecond();
    assert_eq!(visit_time(Some(summertime), Some(&now)), "12 Jul · 10:00");
    assert_eq!(visit_time(Some(1000), Some(&now)), "01 Jan 1970");
    assert_eq!(visit_time(Some(i64::MAX), Some(&now)), "");
}

#[test]
fn downloads_are_status_only_and_never_resolve_as_open_or_reveal_a_path() {
    let mut p = json!({"kind":"downloads","private":false,"rows":[
        {"name":"travel.pdf","status":"complete","received":4632,"private":false,"at":8000,"url":"https://test.invalid/private"},
        {"name":"title.jpg","status":"running","total":88123,"received":u64::MAX,"private":false,"at":4000},
        {"name":"private.tsv","status":"paused","received":0,"private":true,"at":5000},
        {"name":"/private/path/exposed.txt","status":"complete","received":4223,"private":false,"at":6000},
        {"name":"part.csv","status":"running","received":156,"private":false,"at":5500}
    ]});
    let card = rows(&p, 0).unwrap();
    assert_eq!(card["items"].as_array().unwrap().len(), 3);
    assert_eq!(card["items"][0]["detail"], "156 B");
    assert!(card["items"][0]["progress"].is_null());
    assert_eq!(card["items"][1]["progress"], 100);
    assert_eq!(card["items"][2]["detail"], "4.5 KB");
    assert!(!card.to_string().contains("private"));
    p["key"] = json!("a".repeat(64));
    assert!(rows(&p, 0).is_err());
}
