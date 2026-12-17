/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::time::{Duration, Instant};

fn open(chat: &mut Chat, store: &Store, tabs: Value) -> Value {
    let response = chat
        .call(store, "sourceStart", &json!({"owner":1,"private":false,"tabs":tabs}))
        .unwrap();
    json!({"ticket":response["ticket"],"owner":1})
}

fn poll(chat: &mut Chat, store: &Store, data: &Value) -> io::Result<Value> {
    let deadline = Instant::now() + Duration::from_secs(8);
    loop {
        let reply = chat.call(store, "sourcePoll", data)?;
        if reply["pending"] != true {
            return Ok(reply);
        }
        assert!(Instant::now() < deadline);
        std::thread::sleep(Duration::from_millis(1));
    }
}

fn save_note(store: &Store, title: &str, text: &str) -> String {
    let doc = notes::call(store, "create", &json!({"title":title,"markdown":text})).unwrap();
    doc["doc"]["id"].as_str().unwrap().to_string()
}

fn fixture() -> Value {
    json!([{"url":"https://coast.test/gulls?internal=xyz#here","title":"BIRDS","group":"Trip notes","view":541,"current":true},
        {"url":"https://accounts.google.com/","title":"Never list","view":5}])
}

#[test]
fn notes_reading_and_tabs_are_one_reviewed_message_without_hidden_metadata() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    let mut library = reading::Library::default();
    enable(store, &mut chat);
    save_note(
        store,
        "Private note name",
        "Terns nest on the shore.\n![](epoch-asset:12345678901234567890123456789012.png)\n![](dot-asset:22345678901234567890123456789012.png)",
    );
    let url = "https://library.test/cove?local=yes";
    let reading = json!({"url":url,"title":"Saved on Tuesday","capture":json!({"url":url,
        "blocks":[[1,"text","Puffins have a brightly coloured beak during the breeding season."]]}).to_string()});
    library.call(store, "capture", &reading).unwrap();
    let mut p = open(&mut chat, store, fixture());
    let index = poll(&mut chat, store, &p).unwrap();
    assert_eq!(index["rows"].as_array().unwrap().len(), 3);
    for hidden in [
        "local=yes",
        "internal=xyz",
        "Terns",
        "Never list",
        "Puffins",
        "/cove",
        "/gulls",
    ] {
        assert!(!index.to_string().contains(hidden));
    }
    p["query"] = json!("TRIP");
    let matches = chat.call(store, "sourceFind", &p).unwrap();
    assert_eq!(matches["rows"].as_array().unwrap().len(), 1);
    assert_eq!(matches["rows"][0]["kind"], "tab");
    assert_eq!(matches["rows"][0]["detail"], "This tab · coast.test · Trip notes");
    let rows = &index["rows"];
    p["keys"] = json!([rows[1]["key"], rows[0]["key"], rows[2]["key"]]);
    let command = chat.call(store, "sourceChoose", &p).unwrap();
    let mut read = command["next"].clone();
    assert_eq!(read["view"], 541);
    read["ticket"] = p["ticket"].clone();
    read["owner"] = json!(1);
    read["capture"] = json!({"url":read["url"],"blocks":[[1,"text","The gulls arrive at first light."]]})
        .to_string()
        .into();
    let next = chat.call(store, "sourceRead", &read).unwrap();
    assert_eq!(next["pending"], true);
    let response = poll(&mut chat, store, &p).unwrap();
    assert!(poll(&mut chat, store, &p).is_err());
    let context = &response["context"];
    let preview = context["text"].as_str().unwrap();
    assert!(
        preview.contains("[1] Note\nTerns nest")
            && preview.contains("[2] Tab · coast.test\nThe gulls")
            && preview.contains("[3] Saved article · library.test\nPuffins")
    );
    assert_eq!(context["partial"], true);
    for hidden in [
        "epoch-asset",
        "dot-asset",
        "Trip notes",
        "Tuesday",
        "Private note name",
        "internal=xyz",
        "/cove",
        "BIRDS",
        "owner",
        "ticket",
    ] {
        assert!(!response.to_string().contains(hidden));
    }
    let mut allow = request();
    allow["id"] = context["id"].clone();
    allow["owner"] = json!(2);
    assert!(chat.call(store, "approve", &allow).is_err());
    let mut message = request();
    message["owner"] = json!(1);
    message["context"] = context["id"].clone();
    assert!(chat.call(store, "begin", &message).is_err());
    allow["owner"] = json!(1);
    chat.call(store, "approve", &allow).unwrap();
    let sent = chat.call(store, "begin", &message).unwrap();
    let json: Value = serde_json::from_str(sent["body"].as_str().unwrap()).unwrap();
    assert!(
        json["messages"].as_array().unwrap().last().unwrap()["content"]
            .as_str()
            .unwrap()
            .ends_with(preview)
    );
    let finished = respond(store, &mut chat, &sent);
    assert!(!finished.to_string().contains("gulls") && !finished.to_string().contains("Terns"));
    assert!(chat.call(store, "begin", &message).is_err());
}

#[test]
fn missing_replaced_and_trashed_notes_cannot_be_substituted() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);
    for name in ["Dunes", "Lantern", "Low tide"] {
        let record = save_note(store, name, "Original line");
        let mut p = open(&mut chat, store, json!([]));
        p["query"] = json!(name);
        let index = poll(&mut chat, store, &p).unwrap();
        assert_eq!(index["rows"].as_array().unwrap().len(), 1);
        p["keys"] = json!([index["rows"][0]["key"]]);
        let relative = format!("docs/{record}.json");
        if name == "Dunes" {
            store.remove(&relative).unwrap();
        } else if name == "Lantern" {
            store
                .write_json(
                    &relative,
                    &json!({"title":"Lantern","id":record,"markdown":"Replacement"}),
                )
                .unwrap();
        } else {
            let original = store.read_json(&relative).unwrap().unwrap();
            let deletion = notes::call(store, "delete", &json!({"id":record,"expected":original["updatedAt"]})).unwrap();
            assert_eq!(deletion["ok"], true);
        }
        chat.call(store, "sourceChoose", &p).unwrap();
        assert!(poll(&mut chat, store, &p).is_err());
        assert!(chat.picker.is_none() && chat.contexts.is_empty());
    }
}

#[test]
fn cancelling_disabling_and_closing_revoke_picker_tickets() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    let request = json!({"private":false,"owner":1,"tabs":[]});
    assert!(chat.call(store, "sourceStart", &request).is_err());
    enable(store, &mut chat);
    assert!(
        chat.call(store, "sourceStart", &json!({"private":true,"owner":1,"tabs":[]}))
            .is_err()
    );
    for operation in ["release", "sourceCancel", "enable"] {
        let p = open(&mut chat, store, fixture());
        let index = poll(&mut chat, store, &p).unwrap();
        let other = json!({"ticket":p["ticket"],"owner":2});
        assert!(chat.call(store, "sourceFind", &other).is_err());
        assert!(chat.call(store, "sourceCancel", &other).is_err());
        assert_eq!(chat.call(store, "sourceFind", &p).unwrap(), index);
        let mut cancel = p.clone();
        cancel["enabled"] = json!(false);
        chat.call(store, operation, &cancel).unwrap();
        assert!(chat.picker.is_none() && chat.call(store, "sourceFind", &p).is_err());
    }
}

#[test]
fn wrong_view_replayed_step_and_private_page_abort_the_entire_selection() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);
    for mode in ["view", "step", "sensitive", "duplicate", "unknown"] {
        let mut p = open(&mut chat, store, fixture());
        let index = poll(&mut chat, store, &p).unwrap();
        let key = &index["rows"][0]["key"];
        if matches!(mode, "duplicate" | "unknown") {
            p["keys"] = if mode == "duplicate" {
                json!([key, key])
            } else {
                json!(["fake"])
            };
            assert!(chat.call(store, "sourceChoose", &p).is_err());
            continue;
        }
        p["keys"] = json!([key]);
        let mut next = chat.call(store, "sourceChoose", &p).unwrap()["next"].clone();
        next["owner"] = json!(1);
        next["ticket"] = p["ticket"].clone();
        next["capture"]=json!({"url":next["url"],"sensitive":mode=="sensitive","blocks":[[1,"text","This text must never leave the active page."]]}).to_string().into();
        if mode == "view" {
            next["view"] = json!(9);
        } else if mode == "step" {
            next["step"] = json!("fake");
        }
        assert!(chat.call(store, "sourceRead", &next).is_err());
        assert!(chat.picker.is_none() && chat.contexts.is_empty());
    }
}
