/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::super::{Board, Scene};
use super::*;
fn now(s: &str) -> u64 {
    format!("{s}[Europe/Lisbon]")
        .parse::<jiff::Zoned>()
        .unwrap()
        .timestamp()
        .as_millisecond() as u64
}
fn tick(board: &mut Board, action: &str, time: u64) {
    board
        .change("timer", &json!({"command":action,"minutes":5}), time)
        .unwrap();
}

#[test]
fn projected_completion_survives_restart_and_counts_once() {
    let mut b = Board::new("work", "Work", Scene::Coast);
    let at = now("2026-03-19T23:59");
    tick(&mut b, "duration", at);
    tick(&mut b, "start", at);
    let raw = serde_json::to_string(&b).unwrap();
    let mut b: Board = serde_json::from_str(&raw).unwrap();
    let utc = TimeZone::UTC;
    assert_eq!(b.activity.frame(&b.timer, at + 299999, &utc).unwrap()["sessions"], 0);
    for _ in 0..3 {
        let v = b.activity.frame(&b.timer, at + 300000, &utc).unwrap();
        assert_eq!(v["minutes"], 5);
        assert_eq!(v["items"][0]["current"], 1);
        assert_eq!(v["days"][83]["sessions"], 1);
    }
    assert_eq!(raw, serde_json::to_string(&b).unwrap());
    tick(&mut b, "start", at + 300000);
    assert_eq!(b.activity.focus.len(), 1);
    assert_eq!(b.activity.focus[0].sessions, 1);
    tick(&mut b, "duration", at + 600000);
    tick(&mut b, "reset", at + 601000);
    assert_eq!(b.activity.focus[0].sessions, 2);
    assert_eq!(b.activity.focus[0].minutes, 10);
    assert!(b.valid());
}

#[test]
fn partial_minutes_are_never_habits_and_pauses_never_count_twice() {
    let mut b = Board::new("work", "Work", Scene::Coast);
    let at = now("2026-10-25T13:00");
    tick(&mut b, "start", at);
    tick(&mut b, "pause", at + 125000);
    assert!(b.activity.empty());
    tick(&mut b, "start", at + 300000);
    assert!(b.activity.empty());
    assert!(
        b.change("timer", &json!({"command":"duration","minutes":5}), at + 340000)
            .is_err()
    );
    tick(&mut b, "pause", at + 360000);
    tick(&mut b, "reset", at + 410000);
    tick(&mut b, "reset", at + 420000);
    let v = b.activity.read(&b.timer, at + 421000).unwrap();
    assert_eq!(v["partial"], 3);
    assert_eq!(v["sessions"], 0);
    assert_eq!(v["items"][0]["week"], 0);
    assert_eq!(v["items"][0]["current"], 0);
    assert_eq!(v["items"][0]["best"], 0);
}

#[test]
fn seven_local_dates_include_spring_and_autumn_and_missed_today_preserves_streak() {
    for s in ["2026-03-31T12:00", "2026-10-27T12:00"] {
        let at = now(s);
        let zone = TimeZone::get("Europe/Lisbon").unwrap();
        let today = local(at, &zone).unwrap();
        let mut a = Activity::default();
        a.edit("habitAdd", &json!({"name":"Walk"}), today).unwrap();
        let item = a.habits[0].id.clone();
        let mut day = today;
        for i in 1..=7 {
            day = day.yesterday().unwrap();
            let result = a.edit("habitToggle", &json!({"item":item,"day":day.to_string()}), today);
            assert_eq!(result.is_ok(), i < 7);
        }
        let timer = Timer::new(25);
        let v = a.frame(&timer, at, &zone).unwrap();
        assert_eq!(v["items"][0]["week"], 6);
        assert_eq!(v["items"][0]["current"], 6);
        assert_eq!(v["items"][0]["marks"][83], false);
        assert_eq!(v["items"][0]["marks"][77], true);
        assert_eq!(v["days"][83]["id"], today.to_string());
        assert_eq!(v["days"].as_array().unwrap().len(), 84);
        let tomorrow = today.tomorrow().unwrap();
        assert!(
            a.edit("habitToggle", &json!({"item":item,"day":tomorrow.to_string()}), today)
                .is_err()
        );
        let next = a.frame(&timer, at + 86400000, &zone).unwrap();
        assert_eq!(next["items"][0]["current"], 0);
        assert_eq!(next["items"][0]["best"], 6);
    }
}

#[test]
fn checkins_are_bounded_and_keep_their_calendar_day() {
    let mut a = Activity::default();
    let mut d = date(2025, 1, 1);
    a.edit("habitAdd", &json!({"name":"Run"}), d).unwrap();
    let id = a.habits[0].id.clone();
    for _ in 0..440 {
        a.edit("habitToggle", &json!({"item":id,"day":d.to_string()}), d)
            .unwrap();
        d = d.tomorrow().unwrap();
    }
    assert!(a.valid());
    assert_eq!(a.habits[0].days.len(), 400);
    assert!(
        a.edit("habitToggle", &json!({"item":"focus","day":d.to_string()}), d)
            .is_err()
    );
    for name in [" Run ", "RUN", "Focus sessions", "hel\u{202e}lo", ""] {
        assert!(a.edit("habitAdd", &json!({"name":name}), d).is_err());
    }
    a.edit("habitRename", &json!({"item":id,"name":"Morning walk"}), d)
        .unwrap();
    let yesterday = d.yesterday().unwrap();
    a.edit("habitToggle", &json!({"item":id,"day":yesterday.to_string()}), d)
        .unwrap();
    assert_eq!(a.habits[0].days.len(), 398);
    a.habits[0].days[0] = i32::MIN;
    assert!(!a.valid());
    a.edit("habitRemove", &json!({"item":id}), d).unwrap();
    assert!(a.empty());
}
