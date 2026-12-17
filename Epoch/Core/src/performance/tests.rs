/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;

struct Fixture {
    store: Store,
    state: Monitor,
    start: Instant,
}
impl Fixture {
    fn new() -> Self {
        Self {
            store: Store::new(std::env::temp_dir().join(format!("epoch-budget-{}", uuid::Uuid::new_v4()))),
            state: Monitor::default(),
            start: Instant::now(),
        }
    }
    fn ask(&mut self, method: &str, data: Value, seconds: u64) -> io::Result<Value> {
        self.state.request(
            &self.store,
            method,
            &data.to_string(),
            self.start + Duration::from_secs(seconds),
        )
    }
    fn enable(&mut self) -> io::Result<Value> {
        self.ask(
            "save",
            json!({"revision":0,"goal":1024,"idle":30,"initialIdle":120,"currentIdle":120}),
            0,
        )
    }
    fn tick(&mut self, sec: u64, p: &Value) -> io::Result<Value> {
        Ok(self.ask("tick", p.clone(), sec)?["candidate"].clone())
    }
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.store.root());
    }
}
fn sample() -> Value {
    json!({"processes":[
        {"id":u64::MAX,"kind":1,"bytes":134217728,"cpu":3.0},
        {"id":2,"kind":0,"bytes":536870912,"cpu":8.0,"views":[51,52]},
        {"id":3,"kind":0,"bytes":335544320,"cpu":0.1,"views":[53]},
        {"id":4,"kind":0,"bytes":268435456,"cpu":1.1,"views":[54]},
        {"id":5,"kind":2,"bytes":67108864,"cpu":2.1}],
        "choices":[
          {"view":51,"navigation":1,"visit":0},
          {"view":52,"navigation":1,"visit":2},
          {"view":53,"navigation":1,"visit":6},
          {"view":54,"navigation":1,"visit":4}],
        "capacity":17179869184u64, "loaded":7, "asleep":48})
}

#[test]
fn defaults_are_passive_only_the_memory_target_survives_restart() -> io::Result<()> {
    let mut f = Fixture::new();
    let data = f.ask("read", json!({"idle":77}), 0)?;
    assert_eq!(data["delay"], 0);
    assert_eq!(data["idle"], 77);
    assert!(data["intervals"].as_array().unwrap().iter().any(|c| c["value"] == 77));
    for sec in [0, 30, 60, 90, 120] {
        assert!(f.tick(sec, &sample())?.is_null());
    }
    assert!(!f.store.root().exists());
    let saved = f.enable()?;
    assert_eq!(saved["delay"], 30_000);
    assert_eq!(saved["idle"], 30);
    assert_eq!(f.store.read_json(FILE)?.unwrap(), json!({"revision":1,"goal":1024}));
    assert!(f.enable().is_err());
    let stale = json!({"revision":1,"goal":512,"idle":5,"initialIdle":120,"currentIdle":30});
    assert!(f.ask("save", stale, 0).is_err());
    f.state = Monitor::default();
    let data = f.ask("read", json!({"idle":30}), 0)?;
    assert_eq!(data["goal"], 1024);
    let stopped = f.ask(
        "save",
        json!({"revision":1,"goal":0,"idle":0,"initialIdle":30,"currentIdle":30}),
        0,
    )?;
    assert_eq!(stopped["delay"], 0);
    assert!(f.store.root().read_dir()?.count() == 1);
    Ok(())
}

#[test]
fn pressure_is_sustained_and_one_candidate_is_rechecked_after_every_release() -> io::Result<()> {
    let mut f = Fixture::new();
    f.enable()?;
    let p = sample();
    for sec in [0, 30, 59] {
        assert!(f.tick(sec, &p)?.is_null());
    }
    assert_eq!(f.tick(60, &p)?, 53);
    assert!(f.tick(90, &p)?.is_null());
    let mut released = p.clone();
    released["processes"].as_array_mut().unwrap().remove(2);
    assert!(f.tick(120, &released)?.is_null());
    assert!(f.tick(150, &p)?.is_null());
    assert!(f.tick(180, &p)?.is_null());
    // A renderer shared with an embedded frame also comes after an exclusive one.
    let mut shared = p.clone();
    shared["processes"][2]["shared"] = json!(true);
    assert_eq!(f.tick(210, &shared)?, 54);
    Ok(())
}

#[test]
fn resumed_tabs_new_addresses_and_short_spikes_never_get_an_early_discard() -> io::Result<()> {
    let mut f = Fixture::new();
    f.enable()?;
    let mut p = sample();
    assert!(f.tick(0, &p)?.is_null());
    assert!(f.tick(30, &p)?.is_null());
    p["choices"] = json!([{"view":51,"visit":12,"navigation":1},{"view":53,"visit":6,"navigation":2}]);
    assert!(f.tick(60, &p)?.is_null());
    assert!(f.tick(90, &p)?.is_null());
    // Machine suspend, presentation or a busy Hub interrupted the series.
    assert!(f.tick(150, &p)?.is_null());
    assert!(f.tick(180, &p)?.is_null());
    p["choices"] = json!([]);
    assert!(f.tick(210, &p)?.is_null());
    assert!(f.tick(240, &sample())?.is_null());
    f.ask("gap", json!({}), 241)?;
    assert!(f.tick(270, &sample())?.is_null());
    Ok(())
}

#[test]
fn display_samples_never_authorize_sleep_count_processes_once_and_reset_when_closed() -> io::Result<()> {
    let mut f = Fixture::new();
    f.enable()?;
    let p = sample();
    for n in 0..40 {
        let frame = f.ask("sample", p.clone(), n * 2)?;
        assert_eq!(frame["memory"], "1.2 GiB");
        assert_eq!(frame["count"], 5);
        assert_eq!(frame["loaded"], 7);
        assert_eq!(frame["asleep"], 48);
        assert_eq!(frame["over"], true);
        assert_eq!(frame["buckets"][0]["count"], 3);
        assert_eq!(frame["buckets"][0]["memory"], "1.1 GiB");
        assert_eq!(frame["cpu"], if n == 0 { "…" } else { "14%" });
        assert!(!frame.to_string().contains("view"));
        assert_eq!(frame["history"].as_array().unwrap().len(), ((n + 1) as usize).min(30));
        assert!(frame.get("candidate").is_none());
    }
    assert!(f.tick(80, &p)?.is_null());
    f.ask("close", json!({}), 81)?;
    assert_eq!(f.ask("sample", p, 82)?["history"].as_array().unwrap().len(), 1);
    Ok(())
}

#[test]
fn invalid_metrics_or_preferences_never_advance_the_budget() -> io::Result<()> {
    let mut f = Fixture::new();
    f.enable()?;
    let p = sample();
    f.tick(0, &p)?;
    f.tick(30, &p)?;
    for (key, value) in [
        ("cpu", json!(-1)),
        ("kind", json!(6)),
        ("id", json!(4)),
        ("bytes", json!(u64::MAX)),
        ("views", json!([53])),
    ] {
        let mut bad = p.clone();
        bad["processes"][1][key] = value;
        let result = f.state.answer(&f.store, "tick", &bad.to_string());
        assert_eq!(serde_json::from_str::<Value>(&result)?["ok"], false);
        assert!(f.state.pressure.observed.is_empty());
    }
    assert!(f.tick(60, &p)?.is_null());
    for (goal, idle) in [(1, 10), (1536, 2), (75_000, 30)] {
        assert!(
            f.ask(
                "save",
                json!({"goal":goal,"revision":1,"idle":idle,"initialIdle":120,"currentIdle":120}),
                61
            )
            .is_err()
        );
    }
    let old = f.store.read_json(FILE)?;
    assert_eq!(old, Some(json!({"revision":1,"goal":1024})));
    Ok(())
}

#[cfg(unix)]
#[test]
fn redirected_settings_are_refused_and_a_failed_save_cannot_enable_the_timer() -> io::Result<()> {
    let mut f = Fixture::new();
    let path = f.store.root().join(FILE);
    f.ask("read", json!({"idle":120}), 0)?;
    fs::create_dir_all(&path)?;
    assert!(f.enable().is_err());
    assert_eq!(f.ask("read", json!({"idle":120}), 0)?["delay"], 0);
    fs::remove_dir(&path)?;
    let outside = f.store.root().join("unrelated.json");
    fs::write(&outside, r#"{"revision":7,"goal":1536}"#)?;
    std::os::unix::fs::symlink(&outside, &path)?;
    f.state = Monitor::default();
    assert!(f.ask("read", json!({"idle":120}), 1).is_err());
    assert_eq!(fs::read_to_string(outside)?, r#"{"revision":7,"goal":1536}"#);
    Ok(())
}
