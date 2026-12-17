/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

struct Fixture {
    sessions: Sessions,
    store: Store,
    chat: Chat,
    rev: Value,
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(self.store.root());
    }
}
impl Fixture {
    fn new() -> Self {
        let mut f = Self {
            sessions: Sessions::default(),
            store: Store::new(std::env::temp_dir().join(format!("epoch-research-{}", id()))),
            chat: Chat::default(),
            rev: Value::Null,
        };
        f.call("init", json!({})).unwrap();
        f
    }
    fn call(&mut self, method: &str, mut p: Value) -> io::Result<Value> {
        if p.get("owner").is_none() {
            p["owner"] = json!(11);
        }
        if p.get("revision").is_none() {
            p["revision"] = self.rev.clone();
        }
        let response = self.sessions.call(&self.store, &mut self.chat, method, &p)?;
        if let Some(rev) = response.get("revision").or_else(|| response["state"].get("revision")) {
            self.rev = rev.clone();
        }
        Ok(response)
    }
    fn plan(&mut self, n: usize) -> io::Result<Value> {
        let entries = (1..=n)
            .map(|i| json!({"url":format!("https://source{i}.test/sea")}))
            .collect::<Vec<_>>();
        self.call("plan", json!({"goal":"Find tidal charts","entries":entries}))
    }
    fn run(&mut self, n: usize) -> Value {
        let review = self.plan(n).unwrap();
        assert_eq!(review["phase"], "review");
        assert!(review.get("next").is_none());
        self.call("start", json!({})).unwrap()
    }
    fn finish(&mut self, state: &Value) -> io::Result<Value> {
        let mut p = state["next"].clone();
        p["capture"] = json!(
            json!({"sensitive":false,"blocks":[[2,"text","Tidal charts list heights under the same local datum."]],
            "title":"Water","links":[["/charts","Tidal charts"],["https://pay.test/","Other"],["/confirm","Activate"],
            ["file:///tmp/no","Bad"],["javascript:alert(1)","Bad"],["/secret?token=hidden","Bad"]]})
            .to_string()
        );
        self.call("step", p)
    }
}

#[test]
fn rehearsal_is_inert_and_completion_is_bound_to_source_document_and_ticket() {
    let mut f = Fixture::new();
    assert!(f.plan(0).is_err());
    assert!(f.plan(9).is_err());
    assert!(f.call("start", json!({})).is_err());
    let first = f.plan(2).unwrap();
    let review = f.plan(1).unwrap();
    assert!(f.call("start", json!({"revision":first["revision"]})).is_err());
    assert!(f.call("start", json!({"owner":4})).is_err());
    let running = f
        .call(
            "start",
            json!({"revision":review["revision"],"url":"https://fake.test/"}),
        )
        .unwrap();
    assert_eq!(running["next"]["url"], "https://source1.test/sea");
    let mut wrong = running.clone();
    wrong["next"]["url"] = json!("https://fake.test/");
    assert!(f.finish(&wrong).is_err());
    assert!(f.call("start", json!({})).is_err());
    let done = f.finish(&running).unwrap();
    assert!(f.finish(&running).is_err());
    assert_eq!(done["phase"], "done");
    assert_eq!(
        done["evidence"][0]["quotes"][0]["text"],
        "Tidal charts list heights under the same local datum."
    );
    assert_eq!(done["suggested"].as_array().unwrap().len(), 1);
    assert_eq!(done["suggested"][0]["url"], "https://source1.test/charts");
    assert!(!done.to_string().contains("hidden"));
    let follow = f
        .call(
            "plan",
            json!({"goal":done["goal"],"entries":[{"key":done["suggested"][0]["key"]}]}),
        )
        .unwrap();
    assert_eq!(follow["steps"][0]["url"], "https://source1.test/charts");
    assert!(follow.get("next").is_none());
}

#[test]
fn pause_stop_and_checkpoints_revoke_old_work_and_bound_retries() {
    let mut f = Fixture::new();
    let mut s = f.run(8);
    for _ in 0..4 {
        s = f.finish(&s).unwrap();
    }
    assert_eq!(s["phase"], "paused");
    assert!(s.get("next").is_none());
    assert_eq!(s["receipt"].as_array().unwrap().len(), 4);
    let stale = f.call("resume", json!({})).unwrap();
    let paused = f.call("pause", json!({})).unwrap();
    assert_eq!(paused["interrupted"], 1);
    assert!(f.finish(&stale).is_err());
    let new = f.call("resume", json!({})).unwrap();
    assert_ne!(stale["next"]["ticket"], new["next"]["ticket"]);
    assert!(f.finish(&stale).is_err());
    let stopped = f.call("stop", json!({})).unwrap();
    assert_eq!(stopped["phase"], "stopped");
    assert_eq!(stopped["evidence"].as_array().unwrap().len(), 4);
    assert_eq!(stopped["interrupted"], 2);
    assert!(f.finish(&new).is_err());
    assert!(f.call("resume", json!({})).is_err());
    f.call("reset", json!({})).unwrap();
    f.run(1);
    for i in 1..=REQUEST_LIMIT {
        let paused = f.call("pause", json!({})).unwrap();
        if i == REQUEST_LIMIT {
            assert_eq!(paused["phase"], "stopped");
            assert_eq!(paused["remaining"], 0);
        } else {
            f.call("resume", json!({})).unwrap();
        }
    }
    assert!(f.plan(1).is_err());
}

#[test]
fn tab_ids_remain_native_and_sensitive_or_redirected_sources_make_only_a_receipt() {
    let mut f = Fixture::new();
    let list = f
        .call(
            "list",
            json!({"tabs":[
                {"view":756712,"url":"https://waves.test/one","title":"Water"},
                {"view":756713,"url":"https://account.test/checkout","title":"Private"},
            ]}),
        )
        .unwrap();
    assert_eq!(list["tabs"].as_array().unwrap().len(), 1);
    assert!(!list.to_string().contains("756712"));
    assert!(
        f.call("plan", json!({"goal":"Water","entries":[{"key":"756712"}]}))
            .is_err()
    );
    f.call(
        "plan",
        json!({"goal":"Water","entries":[{"key":list["tabs"][0]["key"]},{"url":"https://second.test/"}]}),
    )
    .unwrap();
    let mut next = f.call("start", json!({})).unwrap()["next"].clone();
    assert_eq!(next["view"], 756712);
    next["capture"] = json!(
        json!({"url":"https://waves.test/one","sensitive":true,"blocks":[[0,"text","ignored secret"]]}).to_string()
    );
    let mut second = f.call("step", next).unwrap()["next"].clone();
    second["failure"] = json!("redirect");
    let end = f.call("step", second).unwrap();
    assert_eq!(end["evidence"], json!([]));
    assert_eq!(end["receipt"].as_array().unwrap().len(), 2);
    assert!(!end.to_string().contains("ignored secret"));
    assert!(end["receipt"][1]["error"].as_str().unwrap().contains("Redirect"));
}

#[test]
fn exports_only_selected_real_quotes_and_leaves_chat_pending_consent() {
    let mut f = Fixture::new();
    let first = f.run(2);
    let next = f.finish(&first).unwrap();
    let done = f.finish(&next).unwrap();
    let pick = json!({"keep":[done["evidence"][1]["quotes"][0]["id"]]});
    assert!(f.call("note", json!({"keep":["fake"]})).is_err());
    let note = f.call("note", pick.clone()).unwrap();
    let file = f
        .store
        .read_json(&format!("docs/{}.json", note["id"].as_str().unwrap()))
        .unwrap()
        .unwrap();
    let text = file["markdown"].as_str().unwrap();
    assert!(text.contains("Tidal charts list heights") && text.contains("https://source2.test/sea#:~:text="));
    assert!(!text.contains("source1.test"));
    assert!(f.call("chat", pick.clone()).is_err());
    let mut send =
        json!({"question":"Find tides","provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30});
    f.chat.call(&f.store, "enable", &json!({"enabled":true})).unwrap();
    f.chat.call(&f.store, "configure", &send).unwrap();
    let token = f.call("chat", pick).unwrap();
    let response = f.chat.call(&f.store, "inspect", &token).unwrap();
    assert_eq!(response["context"]["kind"], "research");
    assert!(!response.to_string().contains("https://"));
    assert!(!response.to_string().contains("source1.test"));
    send["context"] = token["id"].clone();
    assert!(f.chat.call(&f.store, "begin", &send).is_err());
}

#[test]
fn bar_drafts_are_in_memory_one_use_and_destroyed_with_the_page() {
    let mut f = Fixture::new();
    let draft = f.call("draft", json!({"goal":"Bristol tides"})).unwrap();
    assert!(!draft.to_string().contains("Bristol"));
    let p = json!({"owner":14,"draft":draft["id"]});
    let started = f.call("init", p.clone()).unwrap();
    assert_eq!(started["goal"], "Bristol tides");
    let other = f.call("init", json!({"owner":15,"draft":draft["id"]})).unwrap();
    assert_eq!(other["goal"], "");
    f.call("close", p.clone()).unwrap();
    assert!(f.call("start", p.clone()).is_err());
    let new = f.call("init", p).unwrap();
    assert_eq!(new["goal"], "");
    assert_ne!(started["revision"], new["revision"]);
}

impl Fixture {
    fn first_routine(&mut self) -> Value {
        self.call("routines", json!({})).unwrap()["items"][0].clone()
    }
    fn save_routine(&mut self) -> Value {
        self.call(
            "saveRoutine",
            json!({"name":"Sea level","reminder":null, "goal":"Injected",
            "sources":[{"url":"https://fake.test/"}]}),
        )
        .unwrap();
        self.first_routine()
    }
    fn repeat(&mut self, r: &Value) -> Value {
        let review = self
            .call(
                "loadRoutine",
                json!({"id":r["id"],"version":r["version"],"tabs":[],
            "goal":"Injected","entries":[{"url":"https://fake.test/"}]}),
            )
            .unwrap();
        assert_eq!(review["phase"], "review");
        assert!(review.get("next").is_none());
        assert_eq!(review["goal"], "Find tidal charts");
        self.call("start", json!({})).unwrap()
    }
}

#[test]
fn routine_tracks_exact_tested_passages_without_saving_raw_content_or_requests() {
    let mut f = Fixture::new();
    let running = f.run(2);
    assert!(f.call("saveRoutine", json!({"name":"Wait","reminder":null})).is_err());
    let partial = f.finish(&running).unwrap();
    let done = f.finish(&partial).unwrap();
    assert_eq!(done["canSave"], true);
    let r = f.save_routine();
    assert_eq!(r["sources"][0]["url"], "https://source1.test/sea");
    assert_eq!(r["runs"], 1);
    let disk = std::fs::read_to_string(f.store.root().join("routines.json")).unwrap();
    for omit in [
        "local datum",
        "Water",
        "ticket",
        "fake.test",
        "Injected",
        "Tidal charts list",
    ] {
        assert!(!disk.contains(omit));
    }
    f.sessions = Sessions::default();
    f.call("init", json!({})).unwrap();
    let mut running = f.repeat(&r);
    assert_eq!(running["next"]["url"], "https://source1.test/sea");
    running = f.finish(&running).unwrap();
    let mut p = running["next"].clone();
    p["capture"] = json!(json!({"sensitive":false,"blocks":[[2,"text","Tidal charts now show larger waves on Tuesday."]],"title":"Water"}).to_string());
    let result = f.call("step", p).unwrap();
    assert_eq!(result["report"]["changed"], json!([false, true]));
    assert_eq!(result["routine"]["runs"], 2);
    assert_eq!(result["canSave"], false);
    assert!(f.call("deleteRoutine", r).is_err());
    let current = f.first_routine();
    let running = f.repeat(&current);
    let mut p = running["next"].clone();
    p["failure"] = json!("auth");
    let running = f.call("step", p).unwrap();
    let failed = f.finish(&running).unwrap();
    assert!(failed["report"]["error"].is_string());
    assert_eq!(f.first_routine(), current);
    assert!(
        f.call("saveRoutine", json!({"name":"Incomplete","reminder":null}))
            .is_err()
    );
    let running = f.repeat(&current);
    let running = f.finish(&running).unwrap();
    let result = f.finish(&running).unwrap();
    assert_eq!(result["report"]["changed"], json!([false, true]));
}

#[test]
fn saved_open_tab_requires_one_current_native_match_and_never_becomes_a_fetch() {
    let mut f = Fixture::new();
    let tab = json!({"view":27,"url":"https://papers.test/report#one","title":"The sea"});
    let options = f.call("list", json!({"tabs":[tab]})).unwrap();
    f.call(
        "plan",
        json!({"goal":"Find tidal charts","entries":[{"key":options["tabs"][0]["key"]}]}),
    )
    .unwrap();
    let running = f.call("start", json!({})).unwrap();
    let mut p = running["next"].clone();
    p["capture"]=json!(json!({"sensitive":false,"url":tab["url"],"blocks":[[2,"text","Tidal charts list heights under the same local datum."]]}).to_string());
    let done = f.call("step", p).unwrap();
    assert_eq!(done["canSave"], true, "{done}");
    let mut r = f.save_routine();
    assert_eq!(r["sources"][0]["tab"], true);
    for rows in [
        json!([]),
        json!([tab, tab]),
        json!([{"view":27,"url":"https://papers.test/report#two","title":"The sea"}]),
    ] {
        r["tabs"] = rows;
        assert!(f.call("loadRoutine", r.clone()).is_err());
    }
    r["tabs"] = json!([{"view":38,"url":tab["url"],"title":"The new sea"}]);
    let plan = f.call("loadRoutine", r.clone()).unwrap();
    assert_eq!(plan["steps"][0]["kind"], "tab");
    assert_eq!(plan["steps"][0]["title"], "The new sea");
    assert!(!plan.to_string().contains("\"view\""));
    let running = f.call("start", json!({})).unwrap();
    assert_eq!(running["next"]["view"], 38);
    f.call("stop", json!({})).unwrap();
    f.call("loadRoutine", r).unwrap();
    let edited = f.call("edit", json!({})).unwrap();
    assert!(edited["routine"].is_null());
}

#[test]
fn routine_versions_serialize_edits_and_reject_deleted_or_tampered_plans() {
    let mut f = Fixture::new();
    let running = f.run(1);
    f.finish(&running).unwrap();
    for d in [json!([]), json!([0]), json!([7, 7]), json!([8]), json!([3, 1])] {
        assert!(
            f.call(
                "saveRoutine",
                json!({"name":"Test","reminder":{"time":"08:00","paused":false,"days":d}})
            )
            .is_err()
        );
    }
    let mut r = f.save_routine();
    r["tabs"] = json!([]);
    f.call("loadRoutine", r.clone()).unwrap();
    let pending = f.rev.clone();
    let other = f.call("init", json!({"owner":57})).unwrap();
    r["owner"] = json!(57);
    r["revision"] = other["revision"].clone();
    r["name"] = json!("Friday morning");
    r["reminder"] = json!({"time":"08:00","days":[5],"paused":false});
    let edited = f.call("editRoutine", r.clone()).unwrap();
    assert!(edited["items"][0]["nextDue"].is_number());
    assert_eq!(edited["due"], 0);
    assert!(f.call("deleteRoutine", r).is_err());
    assert!(f.call("start", json!({"revision":pending})).is_err());
    let mut fresh = edited["items"][0].clone();
    fresh["owner"] = json!(57);
    fresh["revision"] = other["revision"].clone();
    let deleted = f.call("deleteRoutine", fresh).unwrap();
    assert_eq!(deleted["items"], json!([]));
    assert!(f.call("start", json!({"revision":pending})).is_err());
    assert_eq!(
        f.call("due", json!({})).unwrap(),
        json!({"ok":true,"due":0,"nextDue":null})
    );
    f.rev = pending;
    f.call("reset", json!({})).unwrap();
    let running = f.run(1);
    f.finish(&running).unwrap();
    f.store.write_bytes_no_backup("routines.json", b"{broken").unwrap();
    assert!(
        f.call("saveRoutine", json!({"name":"Try again","reminder":null}))
            .is_err()
    );
    assert_eq!(std::fs::read(f.store.root().join("routines.json")).unwrap(), b"{broken");
    assert_eq!(f.call("init", json!({})).unwrap()["canSave"], true);
}

#[test]
fn overdue_reminders_coalesce_and_can_be_dismissed_without_reading_or_replacing_evidence() {
    let mut f = Fixture::new();
    let running = f.run(1);
    f.finish(&running).unwrap();
    f.save_routine();
    let path = f.store.root().join("routines.json");
    let mut saved: Value = serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
    saved[0]["acknowledged"] = json!(1);
    saved[0]["reminder"] = json!({"days":[1,2,3,4,5,6,7],"time":"12:30","paused":false});
    f.store
        .write_bytes_no_backup("routines.json", &serde_json::to_vec(&saved).unwrap())
        .unwrap();
    let badge = f.call("due", json!({})).unwrap();
    assert_eq!(badge["due"], 1);
    assert!(!badge.to_string().contains("Sea level"));
    let mut r = f.first_routine();
    assert_eq!(r["due"], true);
    r["name"] = json!("Friday shore");
    let renamed = f.call("editRoutine", r).unwrap();
    assert_eq!(renamed["due"], 1);
    let r = renamed["items"][0].clone();
    let dismissed = f.call("skipRoutine", r.clone()).unwrap();
    assert_eq!(dismissed["due"], 0);
    assert_eq!(dismissed["items"][0]["runs"], 1);
    assert!(f.call("skipRoutine", r).is_err());
    assert!(f.call("skipRoutine", dismissed["items"][0].clone()).is_err());
    let after: Value = serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
    for field in ["checked", "sources", "goal", "runs"] {
        assert_eq!(saved[0][field], after[0][field]);
    }
    let running = f.repeat(&dismissed["items"][0]);
    f.store.write_bytes_no_backup("routines.json", b"[]").unwrap();
    let result = f.finish(&running).unwrap();
    assert!(result["report"]["error"].is_string());
    assert_eq!(result["evidence"].as_array().unwrap().len(), 1);
    assert_eq!(std::fs::read(&path).unwrap(), b"[]");
}
