/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use crate::ghost::tests::{SITE, report};
use std::io::{BufRead, BufReader, Write};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::net::UnixStream;
use std::path::Path;

struct Client {
    bridge: Bridge,
    runs: Runs,
    peer: BufReader<UnixStream>,
    now: Instant,
    native: Value,
    ui: Value,
    sequence: usize,
}

impl Client {
    fn open() -> Self {
        let now = Instant::now();
        let mut bridge = Bridge::default();
        let mut runs = Runs::new();
        let ui = bridge.call(&mut runs, "start", &json!({}), true, now).unwrap();
        let path = Path::new(ui["path"].as_str().unwrap());
        assert_eq!(path.metadata().unwrap().permissions().mode() & 0o777, 0o600);
        assert_eq!(
            path.parent().unwrap().metadata().unwrap().permissions().mode() & 0o777,
            0o700
        );
        let stream = UnixStream::connect(path).unwrap();
        stream.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
        stream.set_write_timeout(Some(Duration::from_secs(2))).unwrap();
        let native = json!({"lease":ui["lease"]});
        let mut client = Self {
            bridge,
            runs,
            peer: BufReader::new(stream),
            now,
            native,
            ui: ui.clone(),
            sequence: 0,
        };
        client.run("poll");
        assert_ne!(client.ui["socket"], ui["socket"]);
        assert!(!path.exists() && !path.parent().unwrap().exists());
        assert!(UnixStream::connect(path).is_err());
        client
    }

    fn send(&mut self, message: Value) {
        writeln!(self.peer.get_mut(), "{message}").unwrap();
    }
    fn receive(&mut self) -> Value {
        let mut line = String::new();
        let n = self.peer.read_line(&mut line).unwrap();
        assert_ne!(n, 0);
        serde_json::from_str(&line).unwrap()
    }
    fn run(&mut self, method: &str) {
        self.native["token"] = self.ui["pending"]["token"].clone();
        self.ui = self
            .bridge
            .call(&mut self.runs, method, &self.native, true, self.now)
            .unwrap();
    }
    fn start() -> Self {
        let mut c = Self::open();
        c.send(json!({"jsonrpc":"2.0","id":"hello","method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"Fixture MCP"}}}));
        c.send(json!({"jsonrpc":"2.0","method":"notifications/initialized"}));
        c.run("poll");
        assert_eq!(c.receive()["result"]["protocolVersion"], "2025-06-18");
        assert_eq!(c.ui["name"], "Fixture MCP");
        assert_eq!(c.ui["initialized"], true);
        c
    }
    fn propose(&mut self, name: &str, args: Value) {
        self.sequence += 1;
        self.send(
            json!({"jsonrpc":"2.0","method":"tools/call","id":self.sequence,"params":{"name":name,"arguments":args}}),
        );
        self.run("poll");
    }
    fn blocked(&mut self, name: &str, args: Value) {
        self.propose(name, args);
        assert!(self.ui["pending"].is_null());
        let reply = self.receive();
        assert_eq!(reply["result"]["isError"], true, "{reply}");
        assert!(!reply.to_string().contains("low tide"));
    }
    fn approve_visit(&mut self) -> String {
        self.propose("ghost_open", json!({"url":SITE,"isolated":true}));
        assert!(self.ui["pending"]["body"].as_str().unwrap().contains(SITE));
        assert!(self.runs.is_empty());
        self.run("approve");
        assert_eq!(self.ui["transition"]["effect"], "run");
        let review = &self.ui["transition"]["review"];
        let local = review["id"].as_str().unwrap().to_string();
        let task = self.runs.get_mut(&local).unwrap();
        self.native["id"] = json!(local);
        self.native["loading"] = json!(false);
        self.native["url"] = json!(SITE);
        self.native["view"] = json!(71);
        let mut input = self.native.clone();
        input["approval"] = review["approval"].clone();
        task.handle("approve", &input, self.now).unwrap();
        for output in [json!({}), report()] {
            input["ticket"] = task.output()["step"]["ticket"].clone();
            input["result"] = output;
            input["title"] = json!("Shore");
            task.handle("complete", &input, self.now).unwrap();
        }
        assert!(matches!(task.state, State::Ready));
        self.run("complete");
        let result = self.receive();
        assert!(!result.to_string().contains("low tide"));
        let response: Value = serde_json::from_str(result["result"]["content"][0]["text"].as_str().unwrap()).unwrap();
        let guest = response["id"].as_str().unwrap().to_string();
        assert_ne!(local, guest);
        guest
    }
}

#[test]
fn handshake_framing_tools_and_no_access_to_owner_state() {
    let mut c = Client::open();
    c.send(json!({"jsonrpc":"2.0","id":1,"method":"tools/list"}));
    c.run("poll");
    assert_eq!(c.receive()["error"]["code"], -32002);
    c.peer.get_mut().write_all(b"{\"jsonrpc\":").unwrap();
    c.run("poll");
    assert!(!c.ui["initialized"].as_bool().unwrap());
    c.peer.get_mut().write_all(b"\"2.0\",\"id\":2,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"0\",\"clientInfo\":{\"name\":\"Fixture\"}}}\n").unwrap();
    c.send(json!({"jsonrpc":"2.0","method":"notifications/initialized"}));
    c.send(json!({"jsonrpc":"2.0","id":3,"method":"tools/list"}));
    c.run("poll");
    assert_eq!(c.receive()["result"]["protocolVersion"], "2025-11-25");
    let list = c.receive();
    assert_eq!(list["result"]["tools"].as_array().unwrap().len(), 8);
    assert!(!list.to_string().contains("lease"));
    for (name, args) in [
        ("login", json!({})),
        ("ghost_screenshot", json!({})),
        ("ghost_open", json!({"url":SITE,"isolated":false})),
        ("ghost_open", json!({"url":"https://shore.test/checkout"})),
        ("ghost_open", json!({"url":"http://127.0.0.1:2000/test"})),
        ("ghost_open", json!({"url":SITE,"profile":"owner"})),
        ("ghost_read", json!({"id":"any"})),
    ] {
        c.blocked(name, args);
    }
    c.propose("ghost_open", json!({"url":SITE}));
    c.run("decline");
    assert_eq!(c.receive()["result"]["isError"], true);
    assert!(c.runs.is_empty());
}

#[test]
fn disclosure_is_exact_scoped_and_required_before_a_page_action() {
    let mut c = Client::start();
    let guest = c.approve_visit();
    let local = c.native["id"].clone();
    c.blocked("ghost_read", json!({"id":local}));
    c.blocked("ghost_click", json!({"id":guest,"text":"Tide times"}));
    c.propose("ghost_read", json!({"id":guest}));
    let preview = c.ui["pending"]["body"].clone();
    let details = preview.as_str().unwrap();
    assert!(details.contains("low tide") && details.contains("Tide times"));
    for hidden in [
        "Charge",
        "login",
        "/checkout",
        "/hours",
        "namespace",
        "key",
        "node",
        "ticket",
        "secret",
    ] {
        assert!(!details.contains(hidden), "{hidden}");
    }
    c.run("decline");
    assert!(!c.receive().to_string().contains("low tide"));
    c.blocked("ghost_click", json!({"id":guest,"text":"Tide times"}));
    c.propose("ghost_read", json!({"id":guest}));
    c.run("approve");
    assert_eq!(c.receive()["result"]["content"][0]["text"], preview);
    for (name, args) in [
        ("ghost_click", json!({"id":guest,"text":"Tide"})),
        ("ghost_click", json!({"id":guest,"text":"Charge"})),
        (
            "ghost_type",
            json!({"id":guest,"into":"Search the guide","text":"password"}),
        ),
        (
            "ghost_type",
            json!({"id":guest,"into":"Search the guide","text":"1111 2222 3333 4444"}),
        ),
        ("ghost_type", json!({"id":guest,"into":"Tide times","text":"coast"})),
    ] {
        c.blocked(name, args);
    }
    c.propose(
        "ghost_type",
        json!({"id":guest,"into":"Search the guide","text":"coast"}),
    );
    assert!(c.ui["pending"]["body"].as_str().unwrap().contains("coast"));
    c.run("decline");
    assert_eq!(c.receive()["result"]["isError"], true);
    c.propose("ghost_click", json!({"id":guest,"text":"Tide times"}));
    assert!(c.ui["pending"]["body"].as_str().unwrap().contains("/hours"));
    c.run("approve");
    assert_eq!(c.ui["transition"]["review"]["review"].as_array().unwrap().len(), 3);
    assert_eq!(c.ui["busy"], true);
    c.send(json!({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":c.sequence}}));
    assert!(c.bridge.call(&mut c.runs, "poll", &c.native, true, c.now).is_err());
    assert!(c.bridge.0.is_none());
}

#[test]
fn disabling_closing_or_abandoning_a_link_removes_it_and_cannot_reconnect() {
    let now = Instant::now();
    let mut runs = Runs::new();
    for mode in ["disable", "close", "timeout", "drop"] {
        let mut bridge = Bridge::default();
        assert!(bridge.call(&mut runs, "start", &json!({}), false, now).is_err());
        assert!(bridge.call(&mut runs, "start", &json!({"view":5}), true, now).is_err());
        let reply = bridge.call(&mut runs, "start", &json!({}), true, now).unwrap();
        let path = Path::new(reply["path"].as_str().unwrap());
        assert!(path.exists());
        assert!(bridge.call(&mut runs, "start", &json!({}), true, now).is_err());
        assert!(
            bridge
                .call(&mut runs, "stop", &json!({"lease":"wrong"}), true, now)
                .is_err()
        );
        assert!(path.exists());
        match mode {
            "disable" => assert!(bridge.call(&mut runs, "poll", &reply, false, now).is_err()),
            "close" => assert!(bridge.call(&mut runs, "stop", &reply, true, now).is_ok()),
            "timeout" => assert!(bridge.call(&mut runs, "poll", &reply, true, now + LIFETIME).is_err()),
            _ => drop(bridge),
        }
        assert!(!path.exists() && !path.parent().unwrap().exists());
    }
}

#[test]
fn revoked_approvals_and_changed_views_are_not_resurrected() {
    for case in ["replay", "expired", "cancel", "switch", "changed", "takeover"] {
        let mut c = Client::start();
        let guest = c.approve_visit();
        c.propose("ghost_read", json!({"id":guest}));
        c.native["token"] = c.ui["pending"]["token"].clone();
        match case {
            "replay" => c.native["token"] = json!("earlier"),
            "expired" => c.now += Duration::from_secs(90),
            "cancel" => {
                c.send(json!({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":c.sequence}}));
            }
            "switch" => c.native["view"] = json!(57),
            "changed" => c.native["url"] = json!("https://shore.test/bay"),
            _ => c.runs.values_mut().next().unwrap().interrupt(true, "Manual control"),
        }
        assert!(
            c.bridge.call(&mut c.runs, "approve", &c.native, true, c.now).is_err(),
            "{case}"
        );
        assert!(c.bridge.0.is_none());
        let mut line = String::new();
        assert_eq!(c.peer.read_line(&mut line).unwrap(), 0);
    }
}

#[test]
fn frame_bounds_and_request_ids_prevent_floods_and_ambiguous_decisions() {
    let mut c = Client::start();
    // macOS may accept only 8 KiB per socket before the reader runs.
    for _ in 0..4 {
        c.peer.get_mut().write_all(&[b'x'; 4096]).unwrap();
        c.run("poll");
    }
    c.peer.get_mut().write_all(b"x").unwrap();
    assert!(c.bridge.call(&mut c.runs, "poll", &c.native, true, c.now).is_err());
    let mut c = Client::start();
    c.propose("ghost_open", json!({"url":SITE}));
    let token = c.ui["pending"]["token"].clone();
    c.propose("ghost_open", json!({"url":"https://shore.test/bay"}));
    assert_eq!(c.ui["pending"]["token"], token);
    assert_eq!(c.receive()["result"]["isError"], true);
    c.send(
        json!({"jsonrpc":"2.0","method":"tools/call","id":1,"params":{"name":"ghost_open","arguments":{"url":SITE}}}),
    );
    assert!(c.bridge.call(&mut c.runs, "poll", &c.native, true, c.now).is_err());
    assert!(c.runs.is_empty());
}

#[test]
fn connections_can_only_list_navigate_end_or_hand_over_their_own_page() {
    for takeover in [false, true] {
        let mut c = Client::start();
        let guest = c.approve_visit();
        let other = Task::new(&json!({"urls":[SITE]}), c.now).unwrap();
        let other_id = other.id.clone();
        c.runs.insert(other_id.clone(), other);
        c.propose("ghost_list", json!({}));
        let body = c.receive()["result"]["content"][0]["text"]
            .as_str()
            .unwrap()
            .to_string();
        assert_eq!(serde_json::from_str::<Value>(&body).unwrap(), json!([{"id":guest}]));
        c.blocked("ghost_navigate", json!({"id":other_id,"url":SITE}));
        c.blocked("ghost_navigate", json!({"id":guest,"url":"https://shore.test/billing"}));
        c.propose("ghost_navigate", json!({"id":guest,"url":"https://shore.test/map"}));
        assert!(c.ui["pending"]["body"].as_str().unwrap().contains("/map"));
        c.run("decline");
        assert_eq!(c.receive()["result"]["isError"], true);
        let mut params = json!({"id":guest});
        if takeover {
            params["reason"] = json!("Choose a walking route");
        }
        c.propose(if takeover { "request_takeover" } else { "ghost_close" }, params);
        c.run("approve");
        assert_eq!(c.ui["transition"]["effect"], if takeover { "take" } else { "close" });
        assert_eq!(c.receive()["result"]["isError"], false);
        assert!(c.runs.contains_key(&other_id));
        c.blocked("ghost_read", json!({"id":guest}));
    }
}
