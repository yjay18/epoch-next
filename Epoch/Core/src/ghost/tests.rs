/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

pub(super) const SITE: &str = "https://shore.test/guide";
const LINK: &str = "https://shore.test/hours";

#[test]
fn draft_is_explicit_local_and_does_not_allocate_a_task() {
    let mut tasks = Tasks::default();
    let mut chat = Chat::default();
    let mut run = |input: &str, private: bool| {
        let data = json!({"private":private,"input":input});
        tasks.answer(None, &mut chat, "draft", &data.to_string())
    };
    assert_eq!(
        run("/do ghost https://shore.test/guide  tide times", false),
        json!({"ok":true,"url":SITE,"goal":"tide times"})
    );
    assert_eq!(
        run("/ghost low tide", false),
        json!({"ok":true,"url":"","goal":"low tide"})
    );
    assert_eq!(run("/ghost file:///tmp/data", false)["ok"], false);
    assert_eq!(run("/ghost https://shore.test/login", false)["ok"], false);
    assert_eq!(run("/ghosts private", true)["ok"], false);
    assert!(tasks.runs.is_empty());
}

pub(super) fn report() -> Value {
    json!({"url":SITE,"namespace":9007199254740999u64,"doc":44,"sensitive":false,
    "blocks":[[1,"title","Shore"],[1,"text","At low tide the route closes at six in winter."]],
    "controls":[
      {"kind":"link","node":41,"label":"Tide times","href":LINK},
      {"kind":"link","node":42,"label":"Charge","href":"https://shore.test/checkout"},
      {"kind":"submit","node":43,"label":"Whatever"},
      {"kind":"link","node":44,"label":"Outside","href":"file:///Users/private"},
      {"kind":"link","node":45,"label":"Tide times","href":LINK},
      {"kind":"reveal","node":46,"label":"Read more"},
      {"kind":"section","node":47,"label":"Timetables"},
      {"kind":"search","node":48,"label":"Search the guide"}
    ]})
}

struct Run {
    tasks: Tasks,
    chat: Chat,
    now: Instant,
    last: Value,
}
impl Run {
    fn new(urls: Value) -> Self {
        let mut run = Run {
            tasks: Tasks::default(),
            chat: Chat::default(),
            now: Instant::now(),
            last: Value::Null,
        };
        run.send("prepare", json!({"urls":urls,"goal":"low tide"})).unwrap();
        run
    }
    fn send(&mut self, method: &str, mut p: Value) -> io::Result<()> {
        p["private"] = json!(false);
        if p.get("view").is_none() {
            p["view"] = json!(72);
        }
        if p.get("loading").is_none() {
            p["loading"] = json!(false);
        }
        p["id"] = self.last["id"].clone();
        self.last = self.tasks.run(None, &mut self.chat, method, p, self.now)?;
        Ok(())
    }
    fn approve(&mut self) {
        self.send(
            "approve",
            json!({"approval":self.last["approval"],"url":self.last["url"]}),
        )
        .unwrap();
    }
    fn finish(&mut self, result: Value) {
        self.send(
            "complete",
            json!({"ticket":self.last["step"]["ticket"],"url":self.last["step"]["url"],"result":result}),
        )
        .unwrap();
    }
    fn ready() -> Self {
        let mut run = Self::new(json!([SITE]));
        run.approve();
        run.finish(json!({}));
        run.finish(report());
        assert_eq!(run.last["phase"], "ready");
        run
    }
    fn action(&mut self, kind: &str, value: &str) -> io::Result<()> {
        let key = self.last["choices"]
            .as_array()
            .unwrap()
            .iter()
            .find(|r| r["kind"] == kind)
            .unwrap()["key"]
            .clone();
        self.send("action", json!({"url":SITE,"key":key,"value":value}))
    }
}

#[test]
fn no_effect_before_consent_and_no_hidden_destination_or_private_window() {
    for unsafe_url in [
        "file:///tmp/x",
        "http://127.0.0.1:99/test",
        "https://intranet/start",
        "https://a.test/sign-in",
        "https://example.test/checkout",
        "https://t.test/menu?token=private",
        "https://a.test/%64elete",
        "javascript:go()",
        "https://user:pass@shore.test/",
        "https://127.0.0.1/path",
        "https://good.test\\@bad.test",
    ] {
        assert!(address(unsafe_url, false).is_err(), "{unsafe_url}");
    }
    let mut run = Run::new(json!([SITE, SITE, LINK]));
    assert_eq!(run.last["phase"], "review");
    assert_eq!(run.last["review"].as_array().unwrap().len(), 4);
    assert!(run.last["step"].is_null());
    assert!(
        run.tasks
            .run(
                None,
                &mut run.chat,
                "prepare",
                json!({"private":true,"urls":[SITE]}),
                run.now
            )
            .is_err()
    );
    let token = run.last["approval"].clone();
    assert!(run.send("approve", json!({"approval":"invented"})).is_err());
    run.approve();
    assert_eq!(run.last["step"]["kind"], "visit");
    assert_eq!(run.last["step"]["url"], SITE);
    assert!(run.send("approve", json!({"approval":token})).is_err());
    let ticket = run.last["step"]["ticket"].clone();
    assert!(
        run.send("complete", json!({"ticket":ticket,"view":73,"url":SITE}))
            .is_err()
    );
    run.finish(Value::Null);
    assert!(run.send("complete", json!({"ticket":ticket,"url":SITE})).is_err());
    assert_eq!(run.last["step"]["kind"], "read");
    run.finish(report());
    assert_eq!(run.last["step"]["url"], LINK);
    assert_eq!(run.last["sources"][0]["matched"], true);
    assert!(
        run.last["sources"][0]["passages"][0]["text"]
            .as_str()
            .unwrap()
            .contains("route closes")
    );
}

#[test]
fn choices_are_bound_to_the_actual_document_and_links_are_checked_before_visiting() {
    let mut run = Run::ready();
    assert_eq!(run.last["choices"].as_array().unwrap().len(), 4);
    assert!(!run.last.to_string().contains("checkout"));
    let key = run.last["choices"][0]["key"].clone();
    assert!(run.send("action", json!({"url":LINK,"key":key})).is_err());
    assert!(
        run.send("action", json!({"url":SITE,"key":"made-up","command":"visit"}))
            .is_err()
    );
    run.action("link", "").unwrap();
    assert_eq!(run.last["phase"], "review");
    assert!(run.last["review"][1].as_str().unwrap().contains(LINK));
    assert!(run.last["step"].is_null());
    run.approve();
    let command = run.last["step"]["command"].as_str().unwrap();
    let data: Value = serde_json::from_str(command.strip_prefix("ghost:").unwrap()).unwrap();
    assert_eq!(data["doc"], 44);
    assert_eq!(data["namespace"], 9007199254740999u64);
    assert_eq!(data["href"], LINK);
    assert_eq!(data["node"], 41);
    run.finish(json!({"applied":false}));
    assert_eq!(run.last["phase"], "paused");
    assert!(run.last["step"].is_null());
    let mut run = Run::ready();
    run.action("link", "").unwrap();
    run.approve();
    run.finish(json!({"applied":true}));
    assert_eq!(run.last["step"]["kind"], "visit");
    assert_eq!(run.last["step"]["url"], LINK);
}

#[test]
fn typed_text_is_separate_from_page_data_and_approval_can_be_revoked() {
    let mut run = Run::ready();
    assert!(run.action("search", "bad\ntext").is_err());
    assert!(run.action("search", &"x".repeat(161)).is_err());
    run.action("search", "sunrise").unwrap();
    let token = run.last["approval"].clone();
    assert!(run.last["review"][0].as_str().unwrap().contains("sunrise"));
    run.send("cancel", json!({})).unwrap();
    assert!(!run.last.to_string().contains("sunrise"));
    assert!(run.send("approve", json!({"approval":token})).is_err());
    run.action("search", "red sand").unwrap();
    run.approve();
    assert!(run.last["step"]["command"].as_str().unwrap().contains("red sand"));
    run.finish(json!({"applied":true}));
    assert_eq!(run.last["step"]["kind"], "read");
    let mut unsafe_doc = report();
    unsafe_doc["sensitive"] = json!(true);
    unsafe_doc["blocks"] = json!([[1, "text", "sensitive form contents"]]);
    run.finish(unsafe_doc);
    assert_eq!(run.last["phase"], "paused");
    assert!(!run.last.to_string().contains("sensitive form contents"));
}

#[test]
fn pause_takeover_and_timeout_invalidate_in_flight_work() {
    for mode in ["pause", "take"] {
        let mut run = Run::new(json!([SITE, LINK]));
        run.approve();
        let ticket = run.last["step"]["ticket"].clone();
        run.send(mode, json!({})).unwrap();
        assert!(run.send("complete", json!({"url":SITE,"ticket":ticket})).is_err());
        assert!(run.send("return", json!({"url":"https://shore.test/login"})).is_err());
        run.send("return", json!({"url":SITE})).unwrap();
        assert_eq!(run.last["phase"], "review");
        assert_eq!(run.last["review"].as_array().unwrap().len(), 1);
        run.approve();
        assert_eq!(run.last["step"]["kind"], "read");
        run.finish(report());
        assert_eq!(run.last["phase"], "ready");
        let choices = run.last["choices"].clone();
        run.send("close", json!({})).unwrap();
        assert!(run.tasks.runs.is_empty() && !choices.is_null());
    }
    let mut expired = Run::new(json!([SITE]));
    expired.now += APPROVAL;
    assert!(
        expired
            .send("approve", json!({"approval":expired.last["approval"]}))
            .is_err()
    );
    let mut delayed = Run::new(json!([SITE]));
    delayed.approve();
    delayed.now += TIMEOUT;
    delayed.finish(json!({}));
    assert_eq!(delayed.last["phase"], "paused");
    delayed.now += LIFETIME;
    assert!(delayed.send("take", json!({})).is_err());
    assert!(delayed.tasks.runs.is_empty());
}

#[test]
fn changed_sites_are_not_read_and_a_four_step_batch_requires_a_fresh_check_in() {
    let mut moved = Run::new(json!([SITE]));
    moved.approve();
    moved
        .send("complete", json!({"ticket":moved.last["step"]["ticket"],"url":LINK}))
        .unwrap();
    assert_eq!(moved.last["phase"], "paused");
    assert!(moved.last["step"].is_null());
    let mut run = Run::new(json!([SITE, LINK, "https://shore.test/c"]));
    assert_eq!(run.last["later"], 2);
    run.approve();
    run.finish(Value::Null);
    run.finish(report());
    run.finish(Value::Null);
    let mut doc = report();
    doc["url"] = json!(LINK);
    run.finish(doc);
    assert_eq!(run.last["count"], 4);
    assert_eq!(run.last["phase"], "review");
    assert!(run.last["step"].is_null());
    assert!(run.last["review"][0].as_str().unwrap().contains("shore.test/c"));
    run.approve();
    assert_eq!(run.last["count"], 5);
}
