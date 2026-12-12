/*
 * Copyright (c) 2026-present, the Dot developers.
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
            store: Store::new(std::env::temp_dir().join(format!("dot-research-{}", id()))),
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
        if let Some(rev) = response.get("revision") {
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
