/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

fn setup_restyle_chat() -> (Scratch, Chat, crate::restyle::RestyleStore) {
    let scratch = Scratch::new();
    let mut chat = Chat::default();
    let mut restyle = crate::restyle::RestyleStore::default();
    chat.call_with_restyle(&scratch.0, "enable", &json!({"enabled": true}), &mut restyle)
        .unwrap();
    chat.call_with_restyle(&scratch.0, "configure", &request(), &mut restyle)
        .unwrap();
    (scratch, chat, restyle)
}

fn text_sse(text: &str) -> Vec<u8> {
    let ev = json!({"choices":[{"delta":{"content":text}}]});
    format!(
        "data: {ev}\n\ndata: {{\"usage\":{{\"prompt_tokens\":10,\"completion_tokens\":5}}}}\n\ndata: [DONE]\n\n"
    )
    .into_bytes()
}

fn finish_restyle(
    store: &Store,
    chat: &mut Chat,
    restyle: &mut crate::restyle::RestyleStore,
    req: &Value,
    css_reply: &str,
) -> io::Result<Value> {
    let request_id = req["request"].as_str().unwrap();
    let sse = text_sse(css_reply);
    chat.call_with_restyle(
        store,
        "chunk",
        &json!({"request": request_id, "bytes": STANDARD.encode(sse)}),
        restyle,
    )?;
    chat.call_with_restyle(
        store,
        "finish",
        &json!({"request": request_id, "status": 200, "failed": false}),
        restyle,
    )
}

fn sample_outline() -> String {
    json!({
        "sensitive": false,
        "url": "https://docs.example.test/private/path?secret=1",
        "title": "Secret Page Title",
        "colors": {"bg": ["#ffffff"], "text": ["#111111"]},
        "fontSizes": [16],
        "nodes": [{
            "tag": "main",
            "id": "content",
            "classes": ["reader"],
            "role": "main",
            "bg": "#ffffff",
            "color": "#111111",
            "fontSize": 16,
            "text": "Sensitive visible text",
            "value": "Secret input value",
            "href": "https://other.example.test/secret"
        }]
    })
    .to_string()
}

#[test]
fn restyle_yes_card_draft_keep_undo_off_and_refusals() {
    let (scratch, mut chat, mut restyle) = setup_restyle_chat();
    let store = &scratch.0;
    let tab = json!({"view": 7, "url": "https://docs.example.test/page?a=1", "title": "Docs"});

    // Private and temporary windows are refused.
    assert!(
        chat.call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle dark mode",
                "provider": "ollama",
                "model": "small:latest",
                "_private": true,
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .is_err()
    );
    assert!(
        chat.call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle dark mode",
                "provider": "ollama",
                "model": "small:latest",
                "_temporary": true,
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .is_err()
    );

    // Sign-in / account page is refused.
    assert!(
        chat.call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle dark mode",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": {"view": 7, "url": "https://docs.example.test/login", "title": "Sign in"},
            }),
            &mut restyle,
        )
        .is_err()
    );

    // First use on a site in a conversation asks a Yes card without hitting the model.
    let card_res = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle dark mode",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(card_res["continue"], "card");
    assert_eq!(card_res["card"]["title"], "Restyle docs.example.test?");
    let card_id = card_res["card"]["id"].as_str().unwrap().to_owned();

    // Saying Yes triggers the outline action, then builds a scrubbed model request.
    let action = chat
        .call_with_restyle(
            store,
            "cardAnswer",
            &json!({"cardId": card_id, "approved": true}),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(action["continue"], "action");
    assert_eq!(action["action"]["kind"], "restyle_outline");
    let step = action["action"]["step"].as_str().unwrap().to_owned();

    let req1 = chat
        .call_with_restyle(
            store,
            "toolDone",
            &json!({
                "step": step,
                "url": "https://docs.example.test/page?a=1",
                "title": "Docs",
                "outline": sample_outline(),
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(req1["continue"], "request");
    let body1 = req1["body"].as_str().unwrap();
    assert!(body1.contains("docs.example.test"));
    assert!(body1.contains("reader"));
    assert!(!body1.contains("Sensitive visible text"));
    assert!(!body1.contains("Secret input value"));
    assert!(!body1.contains("other.example.test"));
    assert!(!body1.contains("/private/path"));

    // Unsafe model CSS is rejected and never creates a draft.
    assert!(
        finish_restyle(
            store,
            &mut chat,
            &mut restyle,
            &req1,
            "@import url(https://evil.test/x.css); body { color: red; }",
        )
        .is_err()
    );
    assert!(
        restyle
            .effective_css(store, "https://docs.example.test")
            .unwrap()
            .is_none()
    );

    // Valid CSS on a fresh turn (new conversation asks Yes card -> outline -> CSS draft).
    let card2 = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle dark mode",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(card2["continue"], "card");
    let action2 = chat
        .call_with_restyle(
            store,
            "cardAnswer",
            &json!({"cardId": card2["card"]["id"], "approved": true}),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(action2["continue"], "action");
    let req2 = chat
        .call_with_restyle(
            store,
            "toolDone",
            &json!({
                "step": action2["action"]["step"],
                "url": "https://docs.example.test/page?a=1",
                "title": "Docs",
                "outline": sample_outline(),
            }),
            &mut restyle,
        )
        .unwrap();
    let done1 = finish_restyle(
        store,
        &mut chat,
        &mut restyle,
        &req2,
        "body { background-color: #111111; color: #eeeeee; }",
    )
    .unwrap();
    let conv_id = done1["thread"]["id"].as_str().unwrap().to_owned();
    let draft1 = &done1["thread"]["turns"][0]["restyleDraft"];
    assert_eq!(draft1["status"], "pending");
    let draft1_id = draft1["draftId"].as_str().unwrap().to_owned();
    assert_eq!(done1["_restyleChanged"], "https://docs.example.test");
    assert_eq!(
        restyle
            .effective_css(store, "https://docs.example.test")
            .unwrap()
            .as_deref(),
        Some("body { background-color: #111111; color: #eeeeee; }")
    );

    // Keep saves to disk.
    let kept = chat
        .call_with_restyle(
            store,
            "keepRestyle",
            &json!({"conversationId": conv_id, "draftId": draft1_id}),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(kept["thread"]["turns"][0]["restyleDraft"]["status"], "kept");
    assert!(
        chat.call_with_restyle(
            store,
            "keepRestyle",
            &json!({"conversationId": conv_id, "draftId": draft1_id}),
            &mut restyle,
        )
        .is_err()
    );

    // Second draft replaces active CSS temporarily, then Undo restores saved CSS.
    let action3 = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "id": conv_id,
                "turns": 1,
                "question": "/restyle warmer",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(action3["continue"], "action");
    let req3 = chat
        .call_with_restyle(
            store,
            "toolDone",
            &json!({
                "step": action3["action"]["step"],
                "url": "https://docs.example.test/page?a=1",
                "title": "Docs",
                "outline": sample_outline(),
            }),
            &mut restyle,
        )
        .unwrap();
    let done2 = finish_restyle(
        store,
        &mut chat,
        &mut restyle,
        &req3,
        "body { background-color: #221100; }",
    )
    .unwrap();
    let draft2_id = done2["thread"]["turns"][1]["restyleDraft"]["draftId"]
        .as_str()
        .unwrap()
        .to_owned();
    assert_eq!(
        restyle
            .effective_css(store, "https://docs.example.test")
            .unwrap()
            .as_deref(),
        Some("body { background-color: #221100; }")
    );
    let undone = chat
        .call_with_restyle(
            store,
            "undoRestyle",
            &json!({"conversationId": conv_id, "draftId": draft2_id}),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(
        undone["thread"]["turns"][1]["restyleDraft"]["status"],
        "undone"
    );
    assert_eq!(
        restyle
            .effective_css(store, "https://docs.example.test")
            .unwrap()
            .as_deref(),
        Some("body { background-color: #111111; color: #eeeeee; }")
    );

    // /restyle off turns off saved restyle without hitting the model.
    let off = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "id": conv_id,
                "turns": 2,
                "question": "/restyle off",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(off["continue"], "done");
    assert_eq!(off["_restyleChanged"], "https://docs.example.test");
    assert!(
        restyle
            .effective_css(store, "https://docs.example.test")
            .unwrap()
            .is_none()
    );

    // /restyle off also works when no model is chosen yet.
    let no_model_scratch = Scratch::new();
    let mut no_model_chat = Chat::default();
    let mut no_model_restyle = crate::restyle::RestyleStore::default();
    no_model_chat
        .call_with_restyle(&no_model_scratch.0, "enable", &json!({"enabled": true}), &mut no_model_restyle)
        .unwrap();
    let draft = no_model_restyle
        .create_draft(
            &no_model_scratch.0,
            "https://docs.example.test",
            "docs.example.test",
            "body { color: #222; }",
        )
        .unwrap();
    no_model_restyle
        .keep(&no_model_scratch.0, "https://docs.example.test", &draft.draft_id)
        .unwrap();
    let off_no_model = no_model_chat
        .call_with_restyle(
            &no_model_scratch.0,
            "begin",
            &json!({
                "question": "/restyle off",
                "provider": "ollama",
                "model": "",
                "_targetTab": tab,
            }),
            &mut no_model_restyle,
        )
        .unwrap();
    assert_eq!(off_no_model["continue"], "done");
    assert!(
        no_model_restyle
            .effective_css(&no_model_scratch.0, "https://docs.example.test")
            .unwrap()
            .is_none()
    );

    // No on a Yes card is final for that site in that conversation.
    let no_card = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle bold",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": {"view": 8, "url": "https://other.example.test/"},
            }),
            &mut restyle,
        )
        .unwrap();
    assert_eq!(no_card["continue"], "card");
    let no_reply = chat
        .call_with_restyle(
            store,
            "cardAnswer",
            &json!({"cardId": no_card["card"]["id"], "approved": false}),
            &mut restyle,
        )
        .unwrap();
    let declined_conv_id = no_reply["thread"]["id"].as_str().unwrap().to_owned();
    assert!(
        chat.call_with_restyle(
            store,
            "begin",
            &json!({
                "id": declined_conv_id,
                "turns": 1,
                "question": "/restyle bold again",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": {"view": 8, "url": "https://other.example.test/"},
            }),
            &mut restyle,
        )
        .is_err()
    );
}

#[test]
fn restyle_expired_draft_is_marked_after_reload_and_stale_id_rejected() {
    let (scratch, mut chat, mut restyle) = setup_restyle_chat();
    let store = &scratch.0;
    let tab = json!({"view": 7, "url": "https://reload.example.test/", "title": "Reload"});
    let card = chat
        .call_with_restyle(
            store,
            "begin",
            &json!({
                "question": "/restyle crisp",
                "provider": "ollama",
                "model": "small:latest",
                "_targetTab": tab,
            }),
            &mut restyle,
        )
        .unwrap();
    let act = chat
        .call_with_restyle(
            store,
            "cardAnswer",
            &json!({"cardId": card["card"]["id"], "approved": true}),
            &mut restyle,
        )
        .unwrap();
    let req = chat
        .call_with_restyle(
            store,
            "toolDone",
            &json!({
                "step": act["action"]["step"],
                "url": "https://reload.example.test/",
                "title": "Reload",
                "outline": sample_outline(),
            }),
            &mut restyle,
        )
        .unwrap();
    let done = finish_restyle(store, &mut chat, &mut restyle, &req, "body { color: #123; }").unwrap();
    let conv_id = done["thread"]["id"].as_str().unwrap().to_owned();
    let draft_id = done["thread"]["turns"][0]["restyleDraft"]["draftId"]
        .as_str()
        .unwrap()
        .to_owned();

    // Simulate restart: new Chat and empty RestyleStore.
    let mut fresh_chat = Chat::default();
    let mut fresh_restyle = crate::restyle::RestyleStore::default();
    let loaded = fresh_chat
        .call_with_restyle(store, "get", &json!({"id": conv_id}), &mut fresh_restyle)
        .unwrap();
    assert_eq!(
        loaded["thread"]["turns"][0]["restyleDraft"]["status"],
        "expired"
    );
    assert!(
        fresh_chat
            .call_with_restyle(
                store,
                "keepRestyle",
                &json!({"conversationId": conv_id, "draftId": draft_id}),
                &mut fresh_restyle,
            )
            .is_err()
    );
}
