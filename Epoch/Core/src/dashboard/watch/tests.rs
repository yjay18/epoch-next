/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
const T: u64 = 1_704_040_000_000;
const PAGE: &str = "https://station.example.test/levels?site=8#tidal";

struct Fixture {
    store: Store,
    boards: Dashboards,
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(self.store.root());
    }
}

fn page() -> Value {
    json!({"private":false,"url":PAGE,"title":"Coastal station"})
}

fn pick(raw: &str) -> Value {
    json!({"page":page(),"label":"East pier","interval":5,
        "reading":{"value":raw,"locator":{"tag":"span","key":id(),"region":"","anchor":"","path":id(),"units":reading(raw).map(|p|p.0)}}})
}

fn key(result: &Value) -> Value {
    let board = &result["board"];
    let item = &board["watches"][0];
    json!({"id":board["id"],"watch":item["id"],"version":item["version"]})
}

impl Fixture {
    fn empty() -> Self {
        Self {
            store: Store::new(std::env::temp_dir().join(format!("epoch-watch-{}", id()))),
            boards: Dashboards::default(),
        }
    }
    fn call(&mut self, method: &str, p: &Value, at: u64) -> Value {
        self.boards.watch(&self.store, method, p, at).unwrap()
    }
    fn board(&mut self) -> Value {
        self.boards.call(&self.store, "get", &json!({"id":"work"})).unwrap()
    }
    fn save(&mut self, mut proposal: Value) -> Value {
        proposal["id"] = json!("work");
        proposal["revision"] = self.board()["board"]["revision"].clone();
        self.call("watchCreate", &proposal, T)
    }
    fn read(&mut self, raw: &str, at: u64) -> Value {
        let request = key(&self.board());
        let job = self.call("watchFetch", &request, at);
        self.call(
            "watchFinish",
            &json!({"token":job["job"]["token"],"reading":{"value":raw},"page":page()}),
            at,
        )
    }
}

#[test]
fn deadlines_do_not_require_a_busy_loop_and_issued_reads_expire() {
    let mut f = Fixture::empty();
    let preview = f.call("watchPreview", &pick("12.5 m"), T);
    assert!(!preview.to_string().contains("tidal"));
    assert!(!f.store.root().exists());
    let saved = f.save(pick("12.5 m"));
    assert_eq!(saved["board"]["widgets"][0], "watches");
    assert!(!saved.to_string().contains("tidal") && !saved.to_string().contains("locator"));
    assert_eq!(f.call("watchDue", &Value::Null, T + 10)["wait"], 299990);
    let next = f.call("watchDue", &Value::Null, T + 300000);
    assert_eq!(next["job"]["url"], PAGE);
    let token = next["job"]["token"].as_str().unwrap();
    assert!(f.call("watchDue", &Value::Null, T + 300001)["job"].is_null());
    assert!(f.boards.watch(&f.store, "watchFetch", &key(&saved), T).is_err());
    f.boards.checks.expire_all();
    let reply = json!({"token":token,"page":page(),"reading":{"value":"1 m"}});
    assert!(f.boards.watch(&f.store, "watchFinish", &reply, T + 300002).is_err());
    assert_eq!(f.board()["board"]["watches"][0]["value"], "12.5 m");
}

#[test]
fn pausing_deleting_and_replacing_invalidate_pending_reads() {
    let mut f = Fixture::empty();
    let saved = f.save(pick("Ready"));
    let first = key(&saved);
    let stale_job = f.call("watchFetch", &first, T + 1);
    let mut p = first;
    p["paused"] = json!(true);
    let paused = f.call("watchPause", &p, T + 2);
    let completion = json!({"token":stale_job["job"]["token"],"page":page(),"reading":{"value":"Updated"}});
    assert!(f.boards.watch(&f.store, "watchFinish", &completion, T + 3).is_err());
    assert!(f.call("watchDue", &Value::Null, T + 8640000)["wait"].is_null());
    assert!(f.boards.watch(&f.store, "watchFetch", &key(&paused), T).is_err());
    let mut replacement = pick("12 kWh");
    let id = key(&paused);
    replacement["watch"] = id["watch"].clone();
    replacement["version"] = id["version"].clone();
    let moved = f.save(replacement);
    assert_eq!(moved["board"]["watches"][0]["id"], id["watch"]);
    assert_eq!(moved["board"]["watches"][0]["value"], "12 kWh");
    assert_eq!(moved["board"]["watches"][0]["history"].as_array().unwrap().len(), 1);
    let job = f.call("watchFetch", &key(&moved), T + 4);
    let removed = f.call("watchRemove", &key(&moved), T + 5);
    assert_eq!(removed["board"]["watches"], json!([]));
    let late = json!({"token":job["job"]["token"],"page":page(),"reading":{"value":"56 kWh"}});
    assert!(f.boards.watch(&f.store, "watchFinish", &late, T + 6).is_err());
    f.boards = Dashboards::default();
    assert_eq!(f.board()["board"]["watches"], json!([]));
}

#[test]
fn crossings_rearm_and_failed_samples_never_replace_the_last_good_value() {
    let mut f = Fixture::empty();
    let saved = f.save(pick("12.3 m"));
    let mut settings = key(&saved);
    settings["rule"] = json!({"kind":"above","threshold":15});
    settings["label"] = json!("Harbour");
    settings["interval"] = json!(0);
    f.call("watchSettings", &settings, T + 1);
    assert!(f.call("watchDue", &Value::Null, T + 86400000)["wait"].is_null());
    let climbed = f.read("15.4 m", T + 2);
    let item = &climbed["board"]["watches"][0];
    assert_eq!(item["delta"], "+3.1");
    assert_eq!(item["alert"], T + 2);
    assert_eq!(item["points"], "4.0,47.0 216.0,5.0");
    f.call("watchAck", &key(&climbed), T + 3);
    let above = f.read("18 m", T + 4);
    assert!(above["board"]["watches"][0]["alert"].is_null());
    for (time, bad) in [(5, "18 kg"), (6, ""), (7, "Password 22 m")] {
        let result = f.read(bad, T + time);
        let item = &result["board"]["watches"][0];
        assert_eq!(item["value"], "18 m");
        assert_eq!(item["checked"], T + 4);
        assert_eq!(item["status"], "lost");
        assert_eq!(item["history"].as_array().unwrap().len(), 3);
    }
    let below = f.read("14.2 m", T + 8);
    assert_eq!(below["board"]["watches"][0]["delta"], "−3.8");
    f.read("16 m", T + 9);
    f.boards = Dashboards::default();
    let board = f.board();
    let after = &board["board"]["watches"][0];
    assert_eq!(after["alert"], T + 9);
    assert_eq!(after["value"], "16 m");
    assert_eq!(after["history"].as_array().unwrap().len(), 5);
    assert_eq!(board["board"]["revision"], saved["board"]["revision"]);
}

#[test]
fn text_alerts_and_bounded_history() {
    let mut f = Fixture::empty();
    let saved = f.save(pick("Waiting"));
    let mut p = key(&saved);
    p["rule"] = json!({"kind":"above","threshold":4});
    p["label"] = json!("Boarding");
    p["interval"] = json!(30);
    assert!(f.boards.watch(&f.store, "watchSettings", &p, T).is_err());
    p["rule"] = json!({"kind":"contains","text":"OPEN"});
    f.call("watchSettings", &p, T + 1);
    f.read("Boarding open", T + 2);
    let repeated = f.read("Boarding open", T + 3);
    let first = &repeated["board"]["watches"][0];
    assert_eq!(first["checked"], T + 3);
    assert_eq!(first["alert"], T + 2);
    assert_eq!(first["changed"], T + 2);
    assert_eq!(first["points"], "");
    for i in 0..SAMPLES {
        f.read(if i % 2 == 0 { "Now open" } else { "Delayed" }, T + 4 + i as u64);
    }
    let last = f.board();
    assert_eq!(
        last["board"]["watches"][0]["history"].as_array().unwrap().len(),
        SAMPLES
    );
    assert!(!last.to_string().contains("Waiting"));
    assert!(Rule::Stops { text: "open".into() }.fires("Boarding open", "Closed"));
    assert!(!Rule::Stops { text: "open".into() }.fires("Closed", "Delayed"));
}

#[test]
fn private_sensitive_and_cross_page_sources_are_refused() {
    let mut f = Fixture::empty();
    let mut source = page();
    source["input"] = json!("/watch East pier");
    assert_eq!(f.call("watchStart", &source, T)["label"], "East pier");
    source["private"] = json!(true);
    assert!(f.boards.watch(&f.store, "watchStart", &source, T).is_err());
    source["private"] = json!(false);
    for address in [
        "file:///tmp/test",
        "https://example.test/checkout",
        "https://example.test/ok?access_token=secret",
        "https://u:pw@example.test/a",
        "https://bank.example.test/levels",
    ] {
        source["url"] = json!(address);
        assert!(f.boards.watch(&f.store, "watchStart", &source, T).is_err());
    }
    let saved = f.save(pick("10.2 m"));
    let job = f.call("watchFetch", &key(&saved), T + 1);
    let mut other = page();
    other["url"] = json!("https://station.example.test/new-location");
    let wrong = json!({"token":job["job"]["token"],"page":other,"reading":{"value":"1000 m"}});
    let last = f.call("watchFinish", &wrong, T + 2);
    assert_eq!(last["board"]["watches"][0]["value"], "10.2 m");
    assert_eq!(last["board"]["watches"][0]["status"], "blocked");
    assert!(f.boards.watch(&f.store, "watchFinish", &wrong, T + 3).is_err());
}
