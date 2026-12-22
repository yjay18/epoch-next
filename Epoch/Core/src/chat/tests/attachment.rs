/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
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

fn png_chunk(out: &mut Vec<u8>, kind: &[u8; 4], body: &[u8]) {
    out.extend_from_slice(&(body.len() as u32).to_be_bytes());
    out.extend_from_slice(kind);
    out.extend_from_slice(body);
    let mut crc = !0u32;
    for byte in kind.iter().chain(body) {
        crc ^= u32::from(*byte);
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xedb88320 & 0u32.wrapping_sub(crc & 1));
        }
    }
    out.extend_from_slice(&(!crc).to_be_bytes());
}

fn sample_png_with_text(secret_text: &[u8]) -> Vec<u8> {
    let mut png = b"\x89PNG\r\n\x1a\n".to_vec();
    png_chunk(&mut png, b"IHDR", &[0, 0, 0, 1, 0, 0, 0, 1, 8, 2, 0, 0, 0]);
    if !secret_text.is_empty() {
        png_chunk(&mut png, b"tEXt", secret_text);
    }
    // Valid zlib stream containing 1x1 RGB scanline [0, 200, 90, 40].
    png_chunk(
        &mut png,
        b"IDAT",
        &[
            0x78, 0x01, 0x01, 0x04, 0x00, 0xfb, 0xff, 0x00, 0xc8, 0x5a, 0x28, 0x02, 0x45, 0x01, 0x4b,
        ],
    );
    png_chunk(&mut png, b"IEND", &[]);
    png
}

#[test]
fn picture_attachment_strips_metadata_respects_size_cap_and_formats_provider_bodies() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);

    let png_path = store.resolve("harbour-secret.png").unwrap();
    fs::write(&png_path, sample_png_with_text(b"Location\051.5074,-0.1278")).unwrap();
    let preview = chat.call(store, "file", &json!({"owner":2,"path":png_path})).unwrap();
    let context = &preview["context"];
    assert_eq!(context["kind"], "picture");
    assert_eq!(context["filename"], "harbour-secret.png");
    let thumb = context["thumbnail"].as_str().unwrap();
    let clean_png = STANDARD
        .decode(thumb.strip_prefix("data:image/png;base64,").unwrap())
        .unwrap();
    assert!(!clean_png.windows(4).any(|w| w == b"tEXt"));

    let jpg_path = store.resolve("gps-photo.jpg").unwrap();
    fs::write(&jpg_path, include_bytes!("../../../tests/fixtures/orientation-gps.jpg")).unwrap();
    let jpg_preview = chat.call(store, "file", &json!({"owner":2,"path":jpg_path})).unwrap();
    let jpg_thumb = jpg_preview["context"]["thumbnail"].as_str().unwrap();
    let clean_jpg = STANDARD
        .decode(jpg_thumb.strip_prefix("data:image/jpeg;base64,").unwrap())
        .unwrap();
    assert!(!clean_jpg.windows(2).any(|w| w == [0x88, 0x25]));

    let bad_path = store.resolve("broken.png").unwrap();
    fs::write(&bad_path, b"not a png").unwrap();
    assert!(chat.call(store, "file", &json!({"owner":2,"path":bad_path})).is_err());

    let mut huge = sample_png_with_text(&[]);
    huge.resize(crate::chat::attachment::MAX_IMAGE + 1, 0);
    let huge_path = store.resolve("huge.png").unwrap();
    fs::write(&huge_path, huge).unwrap();
    assert!(chat.call(store, "file", &json!({"owner":2,"path":huge_path})).is_err());

    // Re-attach clean PNG and verify OpenAI Responses API body shape.
    let preview = chat.call(store, "file", &json!({"owner":2,"path":png_path})).unwrap();
    let id = preview["context"]["id"].clone();
    let msg = json!({
        "question":"What is shown?","provider":"openai","model":"gpt-6-luna","length":8192,
        "dailyRequests":30,"context":id,"owner":2
    });
    chat.call(store, "configure", &msg).unwrap();
    chat.call(
        store,
        "approve",
        &json!({"id":id,"owner":2,"provider":"openai","model":"gpt-6-luna"}),
    )
    .unwrap();
    let sent = chat.call(store, "begin", &msg).unwrap();
    let body: Value = serde_json::from_str(sent["body"].as_str().unwrap()).unwrap();
    assert!(!sent["body"].as_str().unwrap().contains("harbour-secret"));
    assert!(!sent["body"].as_str().unwrap().contains("51.5074"));
    let parts = body["input"][1]["content"].as_array().unwrap();
    assert_eq!(parts[0]["type"], "input_text");
    assert_eq!(parts[1]["type"], "input_image");
    assert!(
        parts[1]["image_url"]
            .as_str()
            .unwrap()
            .starts_with("data:image/png;base64,")
    );

    let finished = respond(store, &mut chat, &sent);
    assert!(!finished.to_string().contains("data:image/png;base64,"));
    let follow = json!({
        "question":"And now?","provider":"openai","model":"gpt-6-luna","length":8192,
        "dailyRequests":30,"id":finished["thread"]["id"],"turns":1
    });
    let follow_sent = chat.call(store, "begin", &follow).unwrap();
    assert!(!follow_sent["body"].as_str().unwrap().contains("input_image"));
    chat.call(store, "stop", &follow_sent).unwrap();

    // Verify Anthropic body shape puts image block before text block.
    let ant = json!({
        "question":"Describe this","provider":"anthropic","model":"claude-sonnet-5-6","length":8192,
        "dailyRequests":30
    });
    chat.call(store, "configure", &ant).unwrap();
    let ant_prev = chat.call(store, "file", &json!({"owner":2,"path":jpg_path})).unwrap();
    let ant_id = ant_prev["context"]["id"].clone();
    chat.call(
        store,
        "approve",
        &json!({"id":ant_id,"owner":2,"provider":"anthropic","model":"claude-sonnet-5-6"}),
    )
    .unwrap();
    let mut ant_msg = ant.clone();
    ant_msg["context"] = ant_id;
    ant_msg["owner"] = json!(2);
    let ant_sent = chat.call(store, "begin", &ant_msg).unwrap();
    let ant_body: Value = serde_json::from_str(ant_sent["body"].as_str().unwrap()).unwrap();
    let ant_parts = ant_body["messages"][0]["content"].as_array().unwrap();
    assert_eq!(ant_parts[0]["type"], "image");
    assert_eq!(ant_parts[0]["source"]["type"], "base64");
    assert_eq!(ant_parts[0]["source"]["media_type"], "image/jpeg");
    assert_eq!(ant_parts[1]["type"], "text");
    assert_eq!(ant_parts[1]["text"], "Describe this");
}

#[test]
fn pdf_attachment_normalizes_text_preserves_page_counts_and_is_not_persisted() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);

    let pdf_path = store.resolve("field-report.pdf").unwrap();
    fs::write(&pdf_path, b"%PDF-1.4\n%%EOF").unwrap();
    assert!(chat.call(store, "file", &json!({"owner":3,"path":pdf_path})).is_err());
    assert!(
        chat.call(store, "file", &json!({"owner":3,"path":pdf_path,"pdfText":"  \n\t "}))
            .is_err()
    );

    let preview = chat
        .call(
            store,
            "file",
            &json!({
                "owner": 3,
                "path": pdf_path,
                "pdfText": "Page one\r\n\u{000c}Page\u{202e} two",
                "pdfShownPages": 2,
                "pdfTotalPages": 5,
                "pdfTruncated": true
            }),
        )
        .unwrap();
    let ctx = &preview["context"];
    assert_eq!(ctx["kind"], "file");
    assert_eq!(ctx["host"], "Local PDF");
    assert_eq!(ctx["filename"], "field-report.pdf");
    assert_eq!(ctx["partial"], true);
    assert_eq!(ctx["shownPages"], 2);
    assert_eq!(ctx["totalPages"], 5);
    assert_eq!(ctx["text"], "Page one\n\nPage two");

    let mut msg = request();
    msg["context"] = ctx["id"].clone();
    msg["owner"] = json!(3);
    chat.call(
        store,
        "approve",
        &json!({"id":ctx["id"],"owner":3,"provider":"ollama","model":"small:latest"}),
    )
    .unwrap();
    let sent = chat.call(store, "begin", &msg).unwrap();
    let raw_body = sent["body"].as_str().unwrap();
    let parsed_body: Value = serde_json::from_str(raw_body).unwrap();
    assert!(
        parsed_body["messages"][1]["content"]
            .as_str()
            .unwrap()
            .contains("Page one\n\nPage two")
    );
    assert!(!raw_body.contains("field-report"));
    let done = respond(store, &mut chat, &sent);
    assert!(!done.to_string().contains("Page one"));

    let oversized = "x".repeat(MAX_CONTEXT + 50);
    let truncated = chat
        .call(
            store,
            "file",
            &json!({
                "owner": 3,
                "path": pdf_path,
                "pdfText": oversized,
                "pdfShownPages": 1,
                "pdfTotalPages": 1,
                "pdfTruncated": false
            }),
        )
        .unwrap();
    assert_eq!(truncated["context"]["partial"], true);
    assert_eq!(truncated["context"]["text"].as_str().unwrap().len(), MAX_CONTEXT);
}

#[test]
fn image_generation_reserves_budget_bounds_storage_and_exports() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);

    // Ollama and Anthropic do not support image generation.
    assert!(
        chat.call(store, "beginImage", &json!({"provider":"ollama","prompt":"Wave"}))
            .is_err()
    );
    chat.call(
        store,
        "configure",
        &json!({"provider":"anthropic","model":"claude-sonnet-5-6","length":8192,"dailyRequests":30}),
    )
    .unwrap();
    assert!(
        chat.call(store, "beginImage", &json!({"provider":"anthropic","prompt":"Wave"}))
            .is_err()
    );

    chat.call(store, "configure", &json!({
        "provider":"openai","model":"gpt-6-luna","length":32000,"dailyRequests":40,"dailyBudget":"2.00","inputRate":"1.00","outputRate":"2.00"
    })).unwrap();
    assert_eq!(
        chat.call(store, "state", &Value::Null).unwrap()["imageModel"],
        "gpt-image-2.6-flare"
    );
    assert!(chat.call(store, "configure", &json!({
        "provider":"openai","model":"gpt-6-luna","length":32001,"dailyRequests":40,"dailyBudget":"2.00","inputRate":"1.00","outputRate":"2.00"
    })).is_err());

    let list_req = chat.call(store, "models", &json!({"provider":"openai"})).unwrap();
    let models_json = json!({"data":[
        {"id":"gpt-6-luna","created":500},
        {"id":"dall-e-3","created":100},
        {"id":"gpt-image-2.6-flare","created":200},
        {"id":"gpt-image-other","created":400}
    ]})
    .to_string();
    chat.call(
        store,
        "chunk",
        &json!({"request":list_req["request"],"bytes":STANDARD.encode(models_json.as_bytes())}),
    )
    .unwrap();
    let models_done = chat
        .call(store, "finish", &json!({"request":list_req["request"],"status":200}))
        .unwrap();
    assert_eq!(
        models_done["imageModels"],
        json!(["gpt-image-other", "gpt-image-2.6-flare", "dall-e-3"])
    );
    assert_eq!(models_done["discoveredImageModel"], "gpt-image-2.6-flare");
    assert_eq!(
        chat.call(store, "state", &Value::Null).unwrap()["imageModel"],
        "gpt-image-2.6-flare"
    );

    let img_req = chat
        .call(
            store,
            "beginImage",
            &json!({"provider":"openai","prompt":"Calm harbour"}),
        )
        .unwrap();
    let req_body: Value = serde_json::from_str(img_req["body"].as_str().unwrap()).unwrap();
    assert_eq!(req_body["model"], "gpt-image-2.6-flare");
    assert_eq!(req_body["prompt"], "Calm harbour");
    assert!(req_body.get("response_format").is_none());

    let resp = json!({"data":[{"b64_json": STANDARD.encode(sample_png_with_text(b"Private\0secret"))}]}).to_string();
    chat.call(
        store,
        "chunk",
        &json!({"request":img_req["request"],"bytes":STANDARD.encode(resp.as_bytes())}),
    )
    .unwrap();
    let done = chat
        .call(store, "finish", &json!({"request":img_req["request"],"status":200}))
        .unwrap();
    let image_name = done["image"].as_str().unwrap().to_owned();
    assert!(image_name.ends_with(".png"));
    assert_eq!(done["thread"]["turns"][0]["cost"], crate::usage::IMAGE_ESTIMATE_MICROS);
    assert!(done["imageUrl"].as_str().unwrap().starts_with("data:image/png;base64,"));
    let clean_bytes = STANDARD
        .decode(
            done["imageUrl"]
                .as_str()
                .unwrap()
                .strip_prefix("data:image/png;base64,")
                .unwrap(),
        )
        .unwrap();
    assert!(!clean_bytes.windows(4).any(|w| w == b"tEXt"));

    let loaded = chat.call(store, "image", &json!({"name":image_name})).unwrap();
    assert_eq!(loaded["url"], done["imageUrl"]);
    assert_eq!(
        chat.call(store, "imageCheck", &json!({"name":image_name})).unwrap()["ext"],
        "png"
    );

    let export_dir = Scratch::new();
    let export_path = export_dir.0.root().join("harbour.png");
    fs::create_dir_all(export_dir.0.root()).unwrap();
    chat.call(store, "exportImage", &json!({"name":image_name,"path":export_path}))
        .unwrap();
    assert_eq!(fs::read(&export_path).unwrap(), clean_bytes);
    assert!(
        chat.call(
            store,
            "exportImage",
            &json!({"name":image_name,"path":export_dir.0.root().join("wrong.jpg")})
        )
        .is_err()
    );

    // 400 error returns sanitized message and releases held estimate.
    let before_held = chat.call(store, "state", &Value::Null).unwrap()["usage"]["today"]["held"]
        .as_u64()
        .unwrap();
    let failed_req = chat
        .call(store, "beginImage", &json!({"provider":"openai","prompt":"Rejected"}))
        .unwrap();
    let err = chat
        .call(
            store,
            "finish",
            &json!({
                "request": failed_req["request"],
                "status": 400,
                "errorBody": r#"{"error":{"message":"Prompt disallowed"}}"#
            }),
        )
        .unwrap_err();
    assert_eq!(err.to_string(), "Prompt disallowed");
    assert_eq!(
        chat.call(store, "state", &Value::Null).unwrap()["usage"]["today"]["held"],
        before_held
    );

    // Bounded storage: generating > 32 images evicts oldest files so at most 32 remain.
    for i in 0..34 {
        let r = chat
            .call(
                store,
                "beginImage",
                &json!({"provider":"openai","prompt":format!("Wave {i}")}),
            )
            .unwrap();
        chat.call(
            store,
            "chunk",
            &json!({"request":r["request"],"bytes":STANDARD.encode(resp.as_bytes())}),
        )
        .unwrap();
        chat.call(store, "finish", &json!({"request":r["request"],"status":200}))
            .unwrap();
    }
    let count = fs::read_dir(store.resolve("chat/images").unwrap()).unwrap().count();
    assert_eq!(count, crate::chat::MAX_CHAT_IMAGES);

    // Removing a thread deletes its referenced image file.
    let extra_req = chat
        .call(store, "beginImage", &json!({"provider":"openai","prompt":"Delete me"}))
        .unwrap();
    chat.call(
        store,
        "chunk",
        &json!({"request":extra_req["request"],"bytes":STANDARD.encode(resp.as_bytes())}),
    )
    .unwrap();
    let extra_done = chat
        .call(store, "finish", &json!({"request":extra_req["request"],"status":200}))
        .unwrap();
    let extra_img = extra_done["image"].as_str().unwrap().to_owned();
    assert!(store.resolve(&format!("chat/images/{extra_img}")).unwrap().exists());
    chat.call(store, "remove", &json!({"id":extra_done["thread"]["id"]}))
        .unwrap();
    assert!(!store.resolve(&format!("chat/images/{extra_img}")).unwrap().exists());
}

#[test]
fn old_account_length_key_migrates_to_new_reply_tokens_default() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let old = json!({
        "namespace": id(),
        "enabled": true,
        "provider": "ollama",
        "choices": {},
        "length": 1024,
        "limits": Limits::default(),
        "ledger": Ledger::default(),
    });
    store
        .write_bytes_no_backup(ACCOUNT, &serde_json::to_vec(&old).unwrap())
        .unwrap();
    let mut chat = Chat::default();
    let state = chat.call(store, "state", &Value::Null).unwrap();
    assert_eq!(state["length"], 8192);
    chat.call(
        store,
        "configure",
        &json!({"provider":"ollama","model":"small:latest","length":16000,"dailyRequests":30}),
    )
    .unwrap();
    let mut reloaded = Chat::default();
    assert_eq!(reloaded.call(store, "state", &Value::Null).unwrap()["length"], 16000);
    let raw: Value =
        serde_json::from_slice(&crate::storage::read_bytes(store, ACCOUNT, 128 * 1024).unwrap().unwrap()).unwrap();
    assert_eq!(raw["replyTokens"], 16000);
    assert!(raw.get("length").is_none());
}

#[test]
fn session_id_is_stable_across_turns_differs_across_conversations_and_omitted_for_others() {
    let scratch = Scratch::new();
    let store = &scratch.0;
    let mut chat = Chat::default();
    enable(store, &mut chat);

    for prov in ["commandcode", "opencode"] {
        chat.call(
            store,
            "configure",
            &json!({"provider":prov,"model":"m-1","length":8192,"dailyRequests":30}),
        )
        .unwrap();
        let req1 = chat
            .call(
                store,
                "begin",
                &json!({"question":"First","provider":prov,"model":"m-1"}),
            )
            .unwrap();
        let sid1 = req1["sessionId"].as_str().unwrap().to_owned();
        assert!(!sid1.is_empty() && sid1.len() <= 256);
        let done1 = respond(store, &mut chat, &req1);
        let conv1 = done1["thread"]["id"].as_str().unwrap();
        assert_ne!(sid1, conv1);

        let req2 = chat
            .call(
                store,
                "begin",
                &json!({"question":"Second","provider":prov,"model":"m-1","id":conv1,"turns":1}),
            )
            .unwrap();
        assert_eq!(req2["sessionId"].as_str().unwrap(), sid1);
        chat.call(store, "stop", &req2).unwrap();

        let req3 = chat
            .call(
                store,
                "begin",
                &json!({"question":"Other chat","provider":prov,"model":"m-1"}),
            )
            .unwrap();
        assert_ne!(req3["sessionId"].as_str().unwrap(), sid1);
        chat.call(store, "stop", &req3).unwrap();
    }

    for prov in ["openai", "anthropic", "ollama", "gemini"] {
        chat.call(
            store,
            "configure",
            &json!({"provider":prov,"model":"m-1","length":8192,"dailyRequests":30}),
        )
        .unwrap();
        let req = chat
            .call(store, "begin", &json!({"question":"Hi","provider":prov,"model":"m-1"}))
            .unwrap();
        assert!(req.get("sessionId").is_none(), "{prov} must not get sessionId");
        chat.call(store, "stop", &req).unwrap();
    }
}
