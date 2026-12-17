/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
fn now(s: &str) -> Zoned {
    format!("{s}[Europe/Lisbon]").parse().unwrap()
}
fn cities(keys: &[&str]) -> Schedule {
    Schedule {
        cities: keys.iter().copied().map(String::from).collect(),
        events: vec![],
    }
}
#[test]
fn same_instant_crosses_dates_and_fractional_offsets() {
    let schedule = cities(&["Asia/Kathmandu", "America/New_York", "Pacific/Kiritimati"]);
    let frame = schedule.frame(&json!({}), &now("2026-03-16T21:40:42")).unwrap();
    let rows = &frame["rows"];
    assert_eq!(frame["delay"], 18035);
    assert_eq!(rows[0]["time"], "21:40");
    assert_eq!(rows[1]["time"], "03:25");
    assert_eq!(rows[1]["offset"], "UTC+5:45");
    assert_eq!(rows[1]["relative"], "Tomorrow");
    assert_eq!(rows[2]["time"], "17:40");
    assert_eq!(rows[3]["time"], "11:40");
    let preview = schedule
        .frame(&json!({"day":"2026-03-17","minute":75}), &now("2026-03-16T21:40"))
        .unwrap();
    assert_eq!(preview["rows"][2]["relative"], "Yesterday");
    assert_eq!(preview["rows"][2]["time"], "21:15");
    assert_eq!(frame["preview"], false);
    assert_eq!(preview["preview"], true);
}

#[test]
fn shared_meetings_use_both_ends_weekends_and_non_synchronized_dst() {
    let schedule = cities(&["America/New_York"]);
    let meeting = json!({"overlap":true});
    for (date, day, time) in [
        ("2026-03-06T16:42", "2026-03-09", "13:00"),
        ("2026-03-16T09:00", "2026-03-16", "13:00"),
        ("2026-04-06T11:00", "2026-04-06", "14:00"),
        ("2026-10-28T07:00", "2026-10-28", "13:00"),
    ] {
        let frame = schedule.frame(&meeting, &now(date)).unwrap();
        assert_eq!(frame["day"], day);
        assert_eq!(frame["time"], time);
        assert_eq!(frame["rows"][1]["time"], "09:00");
        assert!(frame["rows"].as_array().unwrap().iter().all(|r| r["office"] == true));
    }
    let kathmandu = cities(&["Asia/Kathmandu"]);
    let result = kathmandu.frame(&meeting, &now("2026-03-16T10:45")).unwrap();
    // 11:00 through 11:30 local would end after 17:00 in Kathmandu.
    assert_eq!(result["day"], "2026-03-17");
    assert_eq!(result["time"], "09:00");
    assert!(
        cities(&["Asia/Tokyo", "America/Los_Angeles"])
            .frame(&meeting, &now("2026-03-16T09:30"))
            .is_err()
    );
}

#[test]
fn repeated_hours_have_an_explicit_choice_and_spring_gaps_are_rejected() {
    let scheduled = cities(&["America/Los_Angeles"]);
    assert!(
        scheduled
            .frame(&json!({"day":"2026-03-29","minute":90}), &now("2026-03-28T10:00"))
            .is_err()
    );
    let mut p = json!({"day":"2026-10-25","minute":90});
    let reference = now("2026-10-24T11:00");
    let early = scheduled.frame(&p, &reference).unwrap();
    p["later"] = json!(true);
    let late = scheduled.frame(&p, &reference).unwrap();
    assert_eq!(early["repeated"], true);
    assert_eq!(early["time"], late["time"]);
    assert_eq!(early["rows"][1]["time"], "17:30");
    assert_eq!(late["rows"][1]["time"], "18:30");
}

#[test]
fn deadlines_stay_fixed_when_the_clock_list_or_local_zone_changes() {
    let mut schedule = cities(&["Asia/Kolkata", "America/New_York"]);
    let reference = now("2026-03-27T09:00");
    let p = json!({"zone":"Asia/Kolkata","name":"Boarding","date":"2026-03-29","time":"14:30"});
    schedule.set_event(&p, &reference).unwrap();
    assert_eq!(
        schedule.events[0].at,
        now("2026-03-29T10:00").timestamp().as_millisecond()
    );
    schedule.cities.clear();
    let reloaded: Schedule = serde_json::from_slice(&serde_json::to_vec(&schedule).unwrap()).unwrap();
    assert!(reloaded.valid());
    let overseas = reference.timestamp().to_zoned(resolve("Pacific/Auckland").unwrap());
    let visible = reloaded.frame(&json!({}), &overseas).unwrap();
    let event = &visible["events"][0];
    assert_eq!(event["display"], "2d 0h");
    assert_eq!(event["time"], "14:30");
    assert_eq!(event["zone"], "Asia/Kolkata");
    let target = now("2026-03-29T10:00");
    assert_eq!(reloaded.events[0].view(&target).unwrap()["past"], true);
    assert_eq!(
        reloaded.events[0].view(&now("2026-03-29T09:59:59")).unwrap()["display"],
        "1m"
    );
    assert!(schedule.set_event(&p, &target).is_err());
    assert!(schedule.change("countRemove", &json!({"event":"wrong"}), 0).is_err());
    schedule.change("countRemove", event, 0).unwrap();
    assert!(schedule.empty());
}

#[test]
fn city_search_and_pins_accept_only_bounded_zone_names() {
    let t = now("2026-03-28T10:00");
    for (query, expected) in [
        ("New York", "America/New_York"),
        ("san francisco", "America/Los_Angeles"),
        ("kolkata", "Asia/Kolkata"),
        ("ireland", "Europe/Dublin"),
        ("london", "Europe/London"),
    ] {
        let result = lookup(&json!({"query":query}), &t).unwrap();
        assert_eq!(result["items"][0]["zone"], expected);
    }
    let mut schedule = Schedule::default();
    for invalid in [
        json!(["../unsafe"]),
        json!(["America/New_York", "America/New_York"]),
        json!(["UTC", "a", "b", "c", "d", "e"]),
        json!(["Europe/Nowhere"]),
    ] {
        assert!(schedule.change("clockSet", &json!({"cities":invalid}), 0).is_err());
        assert!(schedule.empty());
    }
    schedule
        .change("clockSet", &json!({"cities":["Asia/Tokyo","Europe/London"]}), 0)
        .unwrap();
    assert!(schedule.valid());
    let p = json!({"name":"Private","zone":"America/New_York","date":"2026-04-01","time":"15:30"});
    assert!(schedule.set_event(&p, &t).is_err());
}
