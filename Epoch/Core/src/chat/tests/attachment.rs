/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */
use super::*;
use std::fs;

#[test]
fn text_attachment_is_the_exact_preview_without_local_name_path_or_followup() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    let file = store.resolve("private-name.txt").unwrap();
    let payload = json!({"owner":1,"path":file});
    assert!(chat.call(store, "file", &payload).is_err());
    enable(store, &mut chat);
    let prefix = format!("{}abc", "海".repeat((MAX_CONTEXT - 4) / 3));
    fs::write(&file, format!("\u{feff}{prefix}🌙never sent")).unwrap();
    let preview = chat.call(store, "file", &payload).unwrap();
    let context = &preview["context"];
    assert_eq!(context["filename"], "private-name.txt");
    assert_eq!(context["partial"], true);
    assert_eq!(context["text"], prefix);
    assert!(context["owner"].is_null());
    let mut input = request();
    input["id"] = context["id"].clone();
    input["owner"] = json!(2);
    assert!(chat.call(store, "inspect", &input).is_err());
    assert!(chat.call(store, "approve", &input).is_err());
    chat.call(store, "discard", &input).unwrap();
    input["owner"] = json!(1);
    let mut with_file = request();
    with_file["context"] = context["id"].clone();
    with_file["owner"] = json!(1);
    assert!(chat.call(store, "begin", &with_file).is_err());
    chat.call(store, "approve", &input).unwrap();
    fs::write(&file, "different text by the time the owner clicks send").unwrap();
    with_file["owner"] = json!(2);
    assert!(chat.call(store, "begin", &with_file).is_err());
    with_file["owner"] = json!(1);
    let sent = chat.call(store, "begin", &with_file).unwrap();
    let body = sent["body"].as_str().unwrap();
    assert!(body.contains(&prefix));
    for raw in [
        "never sent",
        "different text",
        "private-name",
        store.root().to_str().unwrap(),
    ] {
        assert!(!body.contains(raw));
    }
    let finished = respond(store, &mut chat, &sent);
    let raw = finished.to_string();
    assert!(!raw.contains(&prefix) && !raw.contains("private-name"));
    assert!(chat.call(store, "begin", &with_file).is_err());
    let mut next = request();
    next["id"] = finished["thread"]["id"].clone();
    next["turns"] = json!(1);
    let replay = chat.call(store, "begin", &next).unwrap();
    assert!(!replay["body"].as_str().unwrap().contains(&prefix));
}

#[test]
fn empty_binary_oversized_and_unrecognized_files_are_refused_and_close_drops_the_snapshot() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);
    let file = store.resolve("readme.MD").unwrap();
    let payload = json!({"owner":4,"path":file});
    for invalid in [
        vec![],
        vec![b' '; 180],
        vec![0xff, 0xff],
        b"bad\0binary".to_vec(),
        vec![b'x'; 512 * 1024 + 1],
        "a\u{202e}b".as_bytes().to_vec(),
    ] {
        fs::write(&file, invalid).unwrap();
        assert!(chat.call(store, "file", &payload).is_err());
    }
    fs::write(&file, b"one\r\ntwo\rthree").unwrap();
    for name in ["script.html", "private.pem", "data.zip", "untyped"] {
        let path = store.resolve(name).unwrap();
        fs::write(&path, "Readable content.").unwrap();
        assert!(chat.call(store, "file", &json!({"owner":4,"path":path})).is_err());
    }
    #[cfg(unix)]
    {
        let path = store.resolve("linked.txt").unwrap();
        std::os::unix::fs::symlink(&file, &path).unwrap();
        assert!(chat.call(store, "file", &json!({"owner":4,"path":path})).is_err());
    }
    let result = chat.call(store, "file", &payload).unwrap();
    assert_eq!(result["context"]["text"], "one\ntwo\nthree");
    let inspect = json!({"id":result["context"]["id"],"owner":4});
    assert!(chat.call(store, "inspect", &inspect).is_ok());
    chat.call(store, "release", &json!({"owner":4})).unwrap();
    assert!(chat.call(store, "inspect", &inspect).is_err());
}
