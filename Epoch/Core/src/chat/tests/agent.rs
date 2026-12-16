/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */
use super::*;

fn setup_chat() -> (Scratch, Chat) {
    let scratch = Scratch::new();
    let mut chat = Chat::default();
    enable(&scratch.0, &mut chat);
    (scratch, chat)
}

fn tool_sse(id: &str, name: &str, args: &Value) -> Vec<u8> {
    let args_str = serde_json::to_string(args).unwrap();
    let ev = json!({"choices":[{"delta":{"tool_calls":[{"index":0,"id":id,"type":"function","function":{"name":name,"arguments":args_str}}]},"finish_reason":"tool_calls"}]});
    format!("data: {ev}\n\ndata: [DONE]\n\n").into_bytes()
}

fn text_sse(text: &str) -> Vec<u8> {
    let ev = json!({"choices":[{"delta":{"content":text}}]});
    format!("data: {ev}\n\ndata: {{\"usage\":{{\"prompt_tokens\":10,\"completion_tokens\":5}}}}\n\ndata: [DONE]\n\n").into_bytes()
}

fn finish_with(store: &Store, chat: &mut Chat, req: &Value, sse: &[u8]) -> Value {
    let request_id = req["request"].as_str().unwrap();
    chat.call(store, "chunk", &json!({"request": request_id, "bytes": STANDARD.encode(sse)})).unwrap();
    chat.call(store, "finish", &json!({"request": request_id, "status": 200, "failed": false})).unwrap()
}

#[test]
fn do_refuses_private_or_temporary_or_empty_and_ghost_refuses_forms() {
    let (scratch, mut chat) = setup_chat();
    assert!(chat.call(&scratch.0, "begin", &json!({
        "question": "/do check tide",
        "provider": "ollama",
        "model": "small:latest",
        "_private": true,
    })).is_err());
    assert!(chat.call(&scratch.0, "begin", &json!({
        "question": "/do check tide",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
        "_temporary": true,
    })).is_err());
    assert!(chat.call(&scratch.0, "begin", &json!({
        "question": "/do",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
    })).is_err());

    // Ghost open + read + refusal of submit / needsSubmitApproval / type.
    let req1 = chat.call(&scratch.0, "begin", &json!({
        "question": "/do check example.org",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
    })).unwrap();
    let act_open = finish_with(&scratch.0, &mut chat, &req1, &tool_sse("c1", "open", &json!({"url": "https://example.org/"})));
    assert_eq!(act_open["continue"], "action");
    assert_eq!(act_open["action"]["kind"], "agent_ghost_open");
    let req2 = chat.call(&scratch.0, "toolDone", &json!({
        "step": act_open["action"]["step"],
        "ok": true,
        "view": 9001,
        "url": "https://example.org/",
        "title": "Example",
    })).unwrap();
    let opened: Value = serde_json::from_str(req2["body"].as_str().unwrap()).unwrap();
    let tool_out = opened["messages"].as_array().unwrap().last().unwrap()["content"].as_str().unwrap();
    let tab_handle = if tool_out.contains("ghost-1") { "ghost-1" } else { panic!("{tool_out}") };

    // Submitting on a ghost tab is refused without hitting WebContent.
    let req3 = finish_with(&scratch.0, &mut chat, &req2, &tool_sse("c2", "submit", &json!({"tab": tab_handle, "ref": 5})));
    assert_eq!(req3["continue"], "request");
    assert!(req3["body"].as_str().unwrap().contains("Ghost tabs never submit forms."));

    // Dynamic needsSubmitApproval click on a ghost tab is also refused.
    let act_click = finish_with(&scratch.0, &mut chat, &req3, &tool_sse("c3", "click", &json!({"tab": tab_handle, "ref": 6})));
    assert_eq!(act_click["continue"], "action");
    let req4 = chat.call(&scratch.0, "toolDone", &json!({
        "step": act_click["action"]["step"],
        "ok": false,
        "needsSubmitApproval": true,
        "button": "Submit",
    })).unwrap();
    assert!(req4["body"].as_str().unwrap().contains("Ghost tabs never submit forms."));
    let done = finish_with(&scratch.0, &mut chat, &req4, &text_sse("Checked ghost tab."));
    assert_eq!(done["releaseAgent"], true);
}

#[test]
fn signed_in_tab_rules_access_batching_submit_cross_site_sensitive_and_pause() {
    let (scratch, mut chat) = setup_chat();
    // Bank sites, about: and settings are refused before prompting.
    let req_refuse = chat.call(&scratch.0, "begin", &json!({
        "question": "/do open forbidden pages",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
    })).unwrap();
    let r1 = finish_with(&scratch.0, &mut chat, &req_refuse, &tool_sse("u1", "open", &json!({"mode": "tab", "url": "about:epoch-settings"})));
    assert_eq!(r1["continue"], "request");
    assert!(r1["body"].as_str().unwrap().contains("web pages"));
    let r2 = finish_with(&scratch.0, &mut chat, &r1, &tool_sse("u2", "open", &json!({"mode": "tab", "url": "https://my.chase.com/"})));
    assert_eq!(r2["continue"], "request");
    assert!(r2["body"].as_str().unwrap().contains("Payment and bank sites"));
    chat.call(&scratch.0, "stop", &json!({"request": r2["request"]})).unwrap();

    // Signed-in existing tab: per-tab Yes card -> text consent -> 4-step batch -> 5th asks again -> submit has its own Yes card.
    let target = json!({"view": 77, "url": "http://127.0.0.1:4100/app", "title": "Workshop App"});
    let mut req = chat.call(&scratch.0, "begin", &json!({
        "question": "/do fill the order form in my tab",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
        "_targetTab": target,
    })).unwrap();
    assert!(!req["body"].as_str().unwrap().contains("Workshop App"));

    let card_tab = finish_with(&scratch.0, &mut chat, &req, &tool_sse("a1", "open", &json!({"current": true, "mode": "tab"})));
    assert_eq!(card_tab["continue"], "card");
    assert_eq!(card_tab["card"]["title"], "Let Chat use “Workshop App” · 127.0.0.1?");
    let act_acq = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_tab["card"]["id"], "approved": true})).unwrap();
    assert_eq!(act_acq["action"]["kind"], "agent_tab_acquire");
    req = chat.call(&scratch.0, "toolDone", &json!({"step": act_acq["action"]["step"], "ok": true, "url": "http://127.0.0.1:4100/app"})).unwrap();

    // First read triggers site-level text consent once per site per task.
    let card_read = finish_with(&scratch.0, &mut chat, &req, &tool_sse("a2", "read", &json!({"tab": "tab-1"})));
    assert_eq!(card_read["card"]["title"], "Read text on 127.0.0.1?");
    let act_read = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_read["card"]["id"], "approved": true})).unwrap();
    assert_eq!(act_read["action"]["includeText"], true);
    req = chat.call(&scratch.0, "toolDone", &json!({
        "step": act_read["action"]["step"],
        "ok": true,
        "url": "http://127.0.0.1:4100/app",
        "title": "Workshop App",
        "controls": [
            {"ref": 10, "tag": "input", "label": "Item"},
            {"ref": 11, "tag": "button", "label": "Next"},
            {"ref": 12, "tag": "input", "label": "OTP", "sensitive": true},
            {"ref": 13, "tag": "button", "label": "Place order", "submits": true, "method": "post"}
        ],
        "blocks": [[0, "text", "Order page"]]
    })).unwrap();

    // Second read on same site & task does NOT ask again!
    let act_read2 = finish_with(&scratch.0, &mut chat, &req, &tool_sse("a3", "read", &json!({"tab": "tab-1"})));
    assert_eq!(act_read2["continue"], "action");
    assert_eq!(act_read2["action"]["kind"], "agent_tab_read");
    req = chat.call(&scratch.0, "toolDone", &json!({
        "step": act_read2["action"]["step"],
        "ok": true,
        "url": "http://127.0.0.1:4100/app",
        "title": "Workshop App",
        "controls": [
            {"ref": 10, "tag": "input", "label": "Item"},
            {"ref": 11, "tag": "button", "label": "Next"},
            {"ref": 12, "tag": "input", "label": "OTP", "sensitive": true},
            {"ref": 13, "tag": "button", "label": "Place order", "submits": true, "method": "post"}
        ],
        "blocks": [[0, "text", "Order page"]]
    })).unwrap();

    // Click/type batching: step 1 asks batch Yes card (up to 4 actions), steps 2-4 run immediately, step 5 asks again.
    let card_batch = finish_with(&scratch.0, &mut chat, &req, &tool_sse("b1", "type", &json!({"tab": "tab-1", "ref": 10, "text": "Buoy"})));
    assert_eq!(card_batch["card"]["title"], "Allow up to 4 actions on 127.0.0.1?");
    let act_b1 = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_batch["card"]["id"], "approved": true})).unwrap();
    req = chat.call(&scratch.0, "toolDone", &json!({"step": act_b1["action"]["step"], "ok": true})).unwrap();

    for i in 2..=4 {
        let act_i = finish_with(&scratch.0, &mut chat, &req, &tool_sse(&format!("b{i}"), "click", &json!({"tab": "tab-1", "ref": 11})));
        assert_eq!(act_i["continue"], "action", "batch step {i}");
        req = chat.call(&scratch.0, "toolDone", &json!({"step": act_i["action"]["step"], "ok": true, "url": "http://127.0.0.1:4100/app"})).unwrap();
    }
    let card_batch2 = finish_with(&scratch.0, &mut chat, &req, &tool_sse("b5", "click", &json!({"tab": "tab-1", "ref": 11})));
    assert_eq!(card_batch2["continue"], "card");
    assert_eq!(card_batch2["card"]["title"], "Allow up to 4 actions on 127.0.0.1?");
    let act_b5 = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_batch2["card"]["id"], "approved": true})).unwrap();
    req = chat.call(&scratch.0, "toolDone", &json!({"step": act_b5["action"]["step"], "ok": true, "url": "http://127.0.0.1:4100/app"})).unwrap();

    // Form submission / POST click gets its OWN standalone Yes card naming site and button.
    let card_sub = finish_with(&scratch.0, &mut chat, &req, &tool_sse("s1", "click", &json!({"tab": "tab-1", "ref": 13})));
    assert_eq!(card_sub["continue"], "card");
    assert_eq!(card_sub["card"]["title"], "Submit “Place order” on 127.0.0.1?");
    let act_sub = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_sub["card"]["id"], "approved": true})).unwrap();
    assert_eq!(act_sub["action"]["allowSubmit"], true);
    req = chat.call(&scratch.0, "toolDone", &json!({"step": act_sub["action"]["step"], "ok": true, "url": "http://127.0.0.1:4100/done"})).unwrap();

    // Sensitive field pauses and asks owner to take control, releasing tab first.
    let act_rel = finish_with(&scratch.0, &mut chat, &req, &tool_sse("t1", "type", &json!({"tab": "tab-1", "ref": 12, "text": "123456"})));
    assert_eq!(act_rel["action"]["kind"], "agent_tab_release");
    let card_takeover = chat.call(&scratch.0, "toolDone", &json!({"step": act_rel["action"]["step"], "ok": true})).unwrap();
    assert_eq!(card_takeover["continue"], "card");
    assert_eq!(card_takeover["card"]["title"], "Take control on 127.0.0.1 to enter private details");
    req = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card_takeover["card"]["id"], "approved": true})).unwrap();
    assert_eq!(req["continue"], "request");
    assert!(req["body"].as_str().unwrap().contains("lapsed on takeover"));

    // Subsequent action before re-granting access is refused; after re-granting, cross-site nav lapses access immediately.
    let refused_after_takeover = finish_with(&scratch.0, &mut chat, &req, &tool_sse("x1", "click", &json!({"tab": "tab-1", "ref": 11})));
    assert_eq!(refused_after_takeover["continue"], "request");
    assert!(refused_after_takeover["body"].as_str().unwrap().contains("lapsed"));

    // Stop ends cleanly.
    chat.call(&scratch.0, "stop", &json!({"request": refused_after_takeover["request"]})).unwrap();

    // Pause by Focus revokes access and shows Resume/Stop card; Stop finishes cleanly.
    let mut r_focus = chat.call(&scratch.0, "begin", &json!({
        "question": "/do check tab",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
        "_targetTab": target,
    })).unwrap();
    let paused = chat.call(&scratch.0, "agentPause", &json!({"reason": "Focus"})).unwrap();
    assert_eq!(paused["paused"], true);
    assert_eq!(paused["card"]["title"], "Task paused for Focus");
    let ended = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": paused["card"]["id"], "approved": false})).unwrap();
    assert_eq!(ended["releaseAgent"], true);
    assert!(ended.get("thread").is_some());
    let _ = &mut r_focus;
}

#[test]
fn cross_site_navigation_lapses_signed_in_tab_access_immediately() {
    let (scratch, mut chat) = setup_chat();
    let target = json!({"view": 88, "url": "http://127.0.0.1:4200/start", "title": "Start"});
    let req1 = chat.call(&scratch.0, "begin", &json!({
        "question": "/do check page",
        "provider": "ollama",
        "model": "small:latest",
        "_private": false,
        "_targetTab": target,
    })).unwrap();
    let card = finish_with(&scratch.0, &mut chat, &req1, &tool_sse("c1", "open", &json!({"current": true, "mode": "tab"})));
    let act = chat.call(&scratch.0, "cardAnswer", &json!({"cardId": card["card"]["id"], "approved": true})).unwrap();
    let req2 = chat.call(&scratch.0, "toolDone", &json!({"step": act["action"]["step"], "ok": true, "url": "http://127.0.0.1:4200/start"})).unwrap();

    // Native window reports cross-site navigation to a different port.
    let ev = chat.call(&scratch.0, "agentTabEvent", &json!({"view": 88, "kind": "navigated", "url": "http://127.0.0.1:4299/other", "title": "Other"})).unwrap();
    assert_eq!(ev["release"], json!([88]));

    // Next tool call on tab-1 is refused until owner approves a new Yes card.
    let req3 = finish_with(&scratch.0, &mut chat, &req2, &tool_sse("c2", "read", &json!({"tab": "tab-1"})));
    assert_eq!(req3["continue"], "request");
    assert!(req3["body"].as_str().unwrap().contains("lapsed"));
    chat.call(&scratch.0, "stop", &json!({"request": req3["request"]})).unwrap();
}
