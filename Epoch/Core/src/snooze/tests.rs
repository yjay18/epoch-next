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
        Self(Store::new(std::env::temp_dir().join(format!("epoch-snooze-{}", key()))))
    }
}
impl Drop for Profile {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0.root());
    }
}

fn at(s: &str) -> Zoned {
    format!("{s}[Europe/Lisbon]").parse().unwrap()
}
fn millis(s: &str) -> i64 {
    at(s).timestamp().as_millisecond()
}

fn page() -> Value {
    json!({"title":"  West  coast\ntrips  ","url":"https://guide.test/boat?trip=west#hours","private":false,"safe":true,"at":millis("2026-03-29T09:00")})
}

#[test]
fn wall_clock_choices_follow_real_calendar_days() {
    let labels = choices(&at("2026-03-28T16:30")).unwrap();
    let choices_day = &labels["choices"];
    assert_eq!(choices_day[0]["at"], millis("2026-03-28T19:30"));
    assert_eq!(choices_day[1]["at"], millis("2026-03-28T19:00"));
    assert_eq!(choices_day[2]["at"], millis("2026-03-29T09:00"));
    assert_eq!(choices_day[3]["at"], millis("2026-03-30T09:00"));
    assert_eq!(labels["custom"], "2026-03-29 09:00");
    let late = choices(&at("2026-10-19T17:00")).unwrap();
    assert_eq!(late["choices"].as_array().unwrap().len(), 3);
    assert_eq!(late["choices"][2]["at"], millis("2026-10-26T09:00"));
    assert!(deadline(&at("2026-03-28T16:30"), &json!({"custom":"2026-03-29 01:15"})).is_err());
    assert_eq!(
        deadline(&at("2026-03-28T16:30"), &json!({"custom":"2026-03-29 13:15"})).unwrap(),
        millis("2026-03-29T13:15")
    );
}

#[test]
fn only_live_safe_web_destinations_enter_the_queue() {
    let profile = Profile::new();
    for (field, value) in [
        ("private", json!(true)),
        ("safe", json!(false)),
        ("space", json!("../../x")),
        ("url", json!("https://me:password@test.invalid/")),
        ("url", json!("file:///etc/hosts")),
        ("url", json!("https://guide.test/?SESSIONID=123")),
        ("url", json!("https://account.test/checkout")),
        ("url", json!("about:config")),
        ("at", json!(millis("2026-03-28T09:00"))),
        ("at", json!(i64::MAX)),
    ] {
        let mut p = page();
        p[field] = value;
        assert!(call(&profile.0, "add", &p, &at("2026-03-28T15:00")).is_err());
    }
    assert!(!profile.0.root().join(FILE).exists());
}

#[test]
fn returning_after_a_restart_requires_a_matching_delivery_receipt() {
    let profile = Profile::new();
    let now = at("2026-03-28T15:00");
    let saved = call(&profile.0, "add", &page(), &now).unwrap();
    assert_eq!(saved["delay"], 17 * HOUR);
    assert_eq!(saved["title"], "West coast trips");
    assert!(call(&profile.0, "add", &page(), &now).is_err());
    let reopened = Store::new(profile.0.root());
    let list = call(&reopened, "list", &json!({}), &now).unwrap();
    assert_eq!(list["items"][0]["site"], "guide.test");
    assert!(!list.to_string().contains("trip=west"));
    assert_eq!(call(&reopened, "due", &json!({}), &now).unwrap()["items"], json!([]));
    let after = at("2026-03-29T09:00");
    let due = call(&reopened, "due", &json!({}), &after).unwrap();
    assert_eq!(due["items"][0]["url"], page()["url"]);
    assert_eq!(call(&reopened, "due", &json!({}), &after).unwrap(), due);
    let mut reschedule = saved;
    reschedule["custom"] = json!("2026-03-29 10:00");
    call(&reopened, "change", &reschedule, &after).unwrap();
    assert!(call(&reopened, "delivered", &due, &after).is_err());
    assert!(call(&reopened, "remove", &reschedule, &after).is_err());
    let fresh = call(&reopened, "list", &json!({}), &after).unwrap();
    assert_eq!(fresh["delay"], HOUR);
    let ready = call(&reopened, "now", &fresh["items"][0], &after).unwrap();
    assert_eq!(ready["item"]["url"], page()["url"]);
    call(&reopened, "delivered", &json!({"items":[ready["item"]]}), &after).unwrap();
    let empty = call(&reopened, "list", &json!({}), &after).unwrap();
    assert!(empty["delay"].is_null());
    assert_eq!(empty["items"], json!([]));
}

#[test]
fn spaces_stay_distinct_and_large_wakes_are_batched() {
    let profile = Profile::new();
    let now = at("2026-03-28T15:00");
    for _ in 0..24 {
        let mut p = page();
        p["space"] = json!(key());
        call(&profile.0, "add", &p, &now).unwrap();
    }
    let after = at("2026-03-30T09:00");
    let partial = call(&profile.0, "due", &json!({}), &after).unwrap();
    assert_eq!(partial["items"].as_array().unwrap().len(), 20);
    assert_eq!(call(&profile.0, "delivered", &partial, &after).unwrap()["delay"], 0);
    let remaining = call(&profile.0, "due", &json!({}), &after).unwrap();
    assert_eq!(remaining["items"].as_array().unwrap().len(), 4);
    call(&profile.0, "remove", &remaining["items"][1], &after).unwrap();
    assert!(call(&profile.0, "now", &remaining["items"][1], &after).is_err());
}

#[test]
fn damaged_or_linked_files_are_never_replaced() {
    let profile = Profile::new();
    let now = at("2026-03-28T15:00");
    let root = profile.0.root();
    fs::create_dir_all(root).unwrap();
    let file = root.join(FILE);
    fs::write(&file, b"{invalid").unwrap();
    assert!(call(&profile.0, "add", &page(), &now).is_err());
    assert_eq!(fs::read(&file).unwrap(), b"{invalid");
    #[cfg(unix)]
    {
        let other = root.join("other");
        fs::rename(&file, &other).unwrap();
        std::os::unix::fs::symlink(&other, &file).unwrap();
        assert!(call(&profile.0, "add", &page(), &now).is_err());
        assert_eq!(fs::read(&other).unwrap(), b"{invalid");
        assert!(file.is_symlink());
    }
}
