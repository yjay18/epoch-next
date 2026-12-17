/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::time::{SystemTime, UNIX_EPOCH};

struct Scratch(Store);
impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(self.0.root());
    }
}

fn init() -> (Scratch, Dashboards, Value, u64) {
    let s = Scratch(Store::new(std::env::temp_dir().join(format!("epoch-focus-{}", id()))));
    let mut d = Dashboards::default();
    let b = d.call(&s.0, "get", &json!({"id":"studio"})).unwrap();
    let setup = json!({"id":"studio","revision":b["board"]["revision"],"minutes":37,"sites":"news.example.com, Example.com., bücher.test","quiet":true,"panels":true});
    let v = d.call(&s.0, "focusConfigure", &setup).unwrap();
    assert!(d.call(&s.0, "focusConfigure", &setup).is_err());
    let start = json!({"id":"studio","revision":v["board"]["revision"],"command":"start"});
    let out = d.call(&s.0, "timer", &start).unwrap();
    assert_eq!(out["board"]["timer"]["minutes"], 37);
    assert_eq!(out["board"]["focus"]["count"], 2);
    let at = SystemTime::now().duration_since(UNIX_EPOCH).unwrap().as_millis() as u64;
    let active = d
        .native_focus(&s.0, "focusState", &json!({"private":false}), at)
        .unwrap();
    assert_eq!(active["id"], "studio");
    assert_eq!(active["quiet"], true);
    assert_eq!(active["panels"], true);
    (
        s,
        d,
        json!({"private":false,"host":"sports.example.com","rule":"example.com","session":active["session"]}),
        at,
    )
}

#[test]
fn parent_rules_use_host_boundaries_and_validate_before_saving() {
    let rules = parse("M.News.Example.test.\n example.test, EXAMPLE.TEST\nBücher.test,127.0.0.1, [::1]").unwrap();
    assert_eq!(rules.len(), 4);
    assert_eq!(rules[0].host, "example.test");
    assert_eq!(rules[1].host, "xn--bcher-kva.test");
    for bad in [
        "https://example.test",
        "bücher.test/sport",
        "example.test:899",
        "foo@example.test",
        "*",
        "org",
        "*.org",
        "foo..org",
        "hello_12.org",
        "a.x-",
        "1.2",
        "test.com..",
    ] {
        assert!(parse(bad).is_err(), "{bad}");
    }
    let many = (0..101).map(|i| format!("x{i}.example")).collect::<Vec<_>>().join("\n");
    assert!(parse(&many).is_err());
    let (s, mut d, mut q, at) = init();
    for (host, rule) in [
        ("example.com", Some("example.com")),
        ("a.b.example.com.", Some("example.com")),
        ("example.com.fake.org", None),
        ("notexample.com", None),
        ("bücher.test", Some("xn--bcher-kva.test")),
    ] {
        q["host"] = json!(host);
        assert_eq!(d.native_focus(&s.0, "focusMatch", &q, at).unwrap()["rule"], json!(rule));
    }
    assert!(
        crate::bar::suggestions("/focus", true, true, 5)
            .unwrap()
            .as_array()
            .unwrap()
            .iter()
            .all(|item| item["command"] != "/focus")
    );
}

#[test]
fn one_break_survives_restart_expires_at_exact_boundary_and_never_grants_another_site() {
    let (s, mut d, mut q, at) = init();
    let mut other = q.clone();
    other["host"] = json!("bücher.test");
    assert!(d.native_focus(&s.0, "focusAllow", &other, at).is_err());
    d.native_focus(&s.0, "focusAllow", &q, at).unwrap();
    assert!(d.native_focus(&s.0, "focusAllow", &q, at + 1).is_err());
    let mut d = Dashboards::default();
    let state = d.native_focus(&s.0, "focusState", &q, at).unwrap();
    assert_eq!(state["delay"], BREAK);
    assert_eq!(
        d.native_focus(&s.0, "focusMatch", &other, at + 1).unwrap()["rule"],
        "xn--bcher-kva.test"
    );
    q["host"] = json!("EXAMPLE.COM");
    assert!(d.native_focus(&s.0, "focusMatch", &q, at + BREAK - 1).unwrap()["rule"].is_null());
    assert_eq!(
        d.native_focus(&s.0, "focusMatch", &q, at + BREAK).unwrap()["rule"],
        "example.com"
    );
    let end = d.catalog(&s.0).unwrap().boards[2].timer.until.unwrap();
    d.native_focus(&s.0, "focusAllow", &q, end - 1500).unwrap();
    assert_eq!(
        d.native_focus(&s.0, "focusState", &q, end - 1400).unwrap()["delay"],
        1400
    );
    assert_eq!(d.native_focus(&s.0, "focusState", &q, end).unwrap()["active"], false);
    assert!(d.native_focus(&s.0, "focusAllow", &q, end).is_err());
    assert!(d.native_focus(&s.0, "focusEnd", &q, end).is_err());
}

#[test]
fn stale_and_private_windows_cannot_start_a_break_or_end_a_new_session() {
    let (s, mut d, q, at) = init();
    let mut private = q.clone();
    private["private"] = json!(true);
    for method in ["focusState", "focusMatch", "focusAllow", "focusEnd"] {
        assert!(d.native_focus(&s.0, method, &private, at).is_err());
    }
    let other = d.call(&s.0, "get", &json!({"id":"work"})).unwrap();
    let mut change = json!({"id":"work","revision":other["board"]["revision"],"command":"start"});
    assert!(d.call(&s.0, "timer", &change).is_err());
    let ended = d.native_focus(&s.0, "focusEnd", &q, at + 125000).unwrap();
    assert_eq!(ended["board"]["timer"]["status"], "ready");
    change["id"] = json!("studio");
    change["revision"] = ended["board"]["revision"].clone();
    assert_eq!(d.call(&s.0, "activity", &change).unwrap()["partial"], 2);
    d.call(&s.0, "timer", &change).unwrap();
    for name in ["focusAllow", "focusMatch", "focusEnd"] {
        assert!(d.native_focus(&s.0, name, &q, at + 126000).is_err());
    }
}

#[test]
fn custom_duration_and_preferences_leave_a_paused_clock_intact() {
    let (s, mut d, q, at) = init();
    let b = d.call(&s.0, "get", &json!({"id":"studio"})).unwrap();
    let mut fields = json!({"id":"studio","revision":b["board"]["revision"],"command":"pause","minutes":37,"sites":"","quiet":false,"panels":false});
    assert!(d.call(&s.0, "focusConfigure", &fields).is_err());
    let paused = d.call(&s.0, "timer", &fields).unwrap();
    fields["revision"] = paused["board"]["revision"].clone();
    assert!(d.native_focus(&s.0, "focusMatch", &q, at).is_err());
    let configured = d.call(&s.0, "focusConfigure", &fields).unwrap();
    assert_eq!(paused["board"]["timer"], configured["board"]["timer"]);
    fields["revision"] = configured["board"]["revision"].clone();
    for m in [4, 241] {
        fields["minutes"] = json!(m);
        assert!(d.call(&s.0, "focusConfigure", &fields).is_err());
    }
    fields["minutes"] = json!(240);
    assert_eq!(
        d.call(&s.0, "focusConfigure", &fields).unwrap()["board"]["timer"]["remaining"],
        14400000
    );
}
