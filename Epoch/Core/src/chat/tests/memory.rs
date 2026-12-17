/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use crate::sealed::{Purpose, seal};
use zeroize::Zeroizing;

const FACT: &str = "I use British English and prefer distances in kilometres.";
const OTHER: &str = "I enjoy kayaking on the Shannon.";

fn start(chat: &mut Chat, store: &Store, create: bool) -> Value {
    let slot = chat.call(store, "memorySlot", &json!({"owner":1})).unwrap();
    assert_eq!(slot["create"], create);
    chat.unlock_memory(
        store,
        slot["slot"].as_str().unwrap(),
        Zeroizing::new([67; 32]),
        create,
        1,
    )
    .unwrap();
    chat.call(store, "memoryList", &json!({"owner":1})).unwrap()
}

fn add(chat: &mut Chat, store: &Store, editor: &Value, detail: &str) -> Value {
    chat.call(
        store,
        "memorySave",
        &json!({"owner":1,"revision":editor["revision"],"text":detail}),
    )
    .unwrap()
}

fn approve(chat: &mut Chat, store: &Store, editor: &Value) -> Value {
    let mut input = request();
    input["owner"] = json!(1);
    input["id"] = json!("");
    input["revision"] = editor["revision"].clone();
    input["ids"] = json!([editor["items"][0]["id"]]);
    let grant = chat.call(store, "memoryUse", &input).unwrap();
    assert_eq!(grant["count"], 1);
    assert!(!grant.to_string().contains(FACT));
    input["memory"] = grant["token"].clone();
    input
}

#[test]
fn encrypted_details_are_separate_from_plain_chat_data_and_recall() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    let owner = json!({"owner":1});
    assert!(chat.call(store, "memorySlot", &owner).is_err());
    enable(store, &mut chat);
    let initial = start(&mut chat, store, true);
    assert!(chat.call(store, "memoryList", &json!({"owner":2})).is_err());
    let saved = add(&mut chat, store, &initial, FACT);
    let path = store.resolve("chat/memories.dnm").unwrap();
    let sealed = std::fs::read(&path).unwrap();
    assert!(!String::from_utf8_lossy(&sealed).contains(FACT));
    assert!(!store.resolve("chat/memories.dnm.bak").unwrap().exists());
    assert!(
        !chat
            .call(store, "state", &Value::Null)
            .unwrap()
            .to_string()
            .contains(FACT)
    );
    assert!(
        chat.call(store, "memoryClear", &json!({"owner":1,"revision":saved["revision"]}))
            .is_err()
    );
    assert!(
        chat.call(
            store,
            "memorySave",
            &json!({"owner":1,"revision":initial["revision"],"text":"Outdated editor"})
        )
        .is_err()
    );
    chat.call(store, "memoryClose", &owner).unwrap();
    assert!(chat.call(store, "memoryList", &owner).is_err());
    let mut chat = Chat::default();
    let slot = chat.call(store, "memorySlot", &owner).unwrap()["slot"]
        .as_str()
        .unwrap()
        .to_owned();
    assert!(
        chat.unlock_memory(store, &slot, Zeroizing::new([9; 32]), false, 1)
            .is_err()
    );
    assert!(
        chat.unlock_memory(store, &id(), Zeroizing::new([67; 32]), false, 1)
            .is_err()
    );
    assert_eq!(std::fs::read(&path).unwrap(), sealed);
    let restored = start(&mut chat, store, false);
    assert_eq!(restored["items"][0]["text"], FACT);
    let edited = chat
        .call(
            store,
            "memorySave",
            &json!({"owner":1,"revision":restored["revision"],"entry":restored["items"][0]["id"],"text":OTHER}),
        )
        .unwrap();
    assert_eq!(edited["items"][0]["id"], restored["items"][0]["id"]);
    let empty = chat
        .call(
            store,
            "memoryRemove",
            &json!({"owner":1,"revision":edited["revision"],"entry":edited["items"][0]["id"]}),
        )
        .unwrap();
    assert_eq!(empty["items"], json!([]));
    let after = add(&mut chat, store, &empty, OTHER);
    let cleared = chat
        .call(
            store,
            "memoryClear",
            &json!({"owner":1,"revision":after["revision"],"confirm":true}),
        )
        .unwrap();
    assert_eq!(cleared["items"], json!([]));
    let foreign = seal(Purpose::Recall, &Zeroizing::new([67; 32]), &slot, "details", b"[]").unwrap();
    std::fs::write(&path, &foreign).unwrap();
    chat.call(store, "memoryClose", &owner).unwrap();
    assert!(
        chat.unlock_memory(store, &slot, Zeroizing::new([67; 32]), false, 1)
            .is_err()
    );
    assert_eq!(std::fs::read(&path).unwrap(), foreign);
}

#[test]
fn explicit_selection_is_one_use_and_bound_to_the_document_provider_model_and_thread() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);
    let initial = start(&mut chat, store, true);
    let first = add(&mut chat, store, &initial, OTHER);
    let second = add(&mut chat, store, &first, FACT);
    let input = approve(&mut chat, store, &second);
    for (field, changed) in [
        ("owner", json!(2)),
        ("provider", json!("openai")),
        ("model", json!("other:latest")),
        ("id", json!(id())),
        ("memory", json!(id())),
    ] {
        let mut bad = input.clone();
        bad[field] = changed;
        assert!(chat.call(store, "begin", &bad).is_err());
    }
    assert!(chat.call(store, "memoryList", &json!({"owner":1})).is_err());
    let outgoing = chat.call(store, "begin", &input).unwrap();
    let body = outgoing["body"].as_str().unwrap();
    assert!(body.contains(FACT));
    assert!(!body.contains(OTHER));
    let done = respond(store, &mut chat, &outgoing);
    assert!(!done.to_string().contains(FACT));
    assert!(chat.call(store, "begin", &input).is_err());
    let mut follow = request();
    follow["id"] = done["thread"]["id"].clone();
    follow["turns"] = json!(1);
    let replay = chat.call(store, "begin", &follow).unwrap();
    assert!(!replay["body"].as_str().unwrap().contains(FACT));
    respond(store, &mut chat, &replay);
    let again = start(&mut chat, store, false);
    let approved = approve(&mut chat, store, &again);
    chat.call(store, "configure", &request()).unwrap();
    assert!(chat.call(store, "begin", &approved).is_err());
    let again = start(&mut chat, store, false);
    let approved = approve(&mut chat, store, &again);
    chat.call(store, "enable", &json!({"enabled":false})).unwrap();
    chat.call(store, "enable", &json!({"enabled":true})).unwrap();
    assert!(chat.call(store, "begin", &approved).is_err());
}

#[test]
fn credentials_control_characters_and_failed_writes_do_not_change_saved_details() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);
    let list = start(&mut chat, store, true);
    for text in [
        "<img>",
        "a\nb",
        "CVV 123",
        "passcode 0000",
        "1111-2222-3333-4444",
        "Bearer value",
        "api key abc",
        "https://example.test",
        "abc\u{202e}def",
        &"x".repeat(241),
    ] {
        assert!(
            chat.call(
                store,
                "memorySave",
                &json!({"owner":1,"text":text,"revision":list["revision"]})
            )
            .is_err()
        );
    }
    let path = store.resolve("chat/memories.dnm").unwrap();
    std::fs::create_dir(&path).unwrap();
    assert!(
        chat.call(
            store,
            "memorySave",
            &json!({"owner":1,"text":FACT,"revision":list["revision"]})
        )
        .is_err()
    );
    assert_eq!(chat.call(store, "memoryList", &json!({"owner":1})).unwrap(), list);
    assert!(path.is_dir());
}
