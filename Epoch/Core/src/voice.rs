/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Policy and text preparation for dictation and voice chat.
//! Native speech recognition runs on-device; policy checks run here.

use crate::page_context::{SharePolicy, classify};
use serde_json::{Value, json};

pub(crate) const MAX_DICTATION_BYTES: usize = 4096;
pub(crate) const MAX_QUESTION_BYTES: usize = 16 * 1024;
pub(crate) const MAX_SPEECH_CHARS: usize = 8000;
pub(crate) const SILENCE_TIMEOUT_MS: u32 = 2000;
const MIN_AUTOSEND_CHARS: usize = 8;
const MIN_AUTOSEND_WORDS: usize = 2;

pub(crate) fn can_dictate(
    url: &str,
    title: &str,
    is_private: bool,
    presenting: bool,
    sensitive_input: bool,
    capturing: bool,
) -> Result<(), &'static str> {
    if is_private {
        return Err("Dictation isn’t available in private windows");
    }
    if presenting {
        return Err("Dictation isn’t available during a presentation");
    }
    if sensitive_input {
        return Err("Dictation isn’t available in password or payment fields");
    }
    if capturing {
        return Err("Dictation isn’t available while this tab is capturing audio or video");
    }
    match classify(url, title) {
        SharePolicy::Allowed => Ok(()),
        SharePolicy::NeedsApproval | SharePolicy::Refused => {
            Err("Dictation isn’t available on this page")
        }
    }
}

fn truncate_utf8(input: &str, max_bytes: usize) -> &str {
    if input.len() <= max_bytes {
        return input;
    }
    let mut end = max_bytes;
    while end > 0 && !input.is_char_boundary(end) {
        end -= 1;
    }
    &input[..end]
}

fn is_hidden_format_char(ch: char) -> bool {
    matches!(
        ch,
        '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}'..='\u{200f}'
    )
}

pub(crate) fn sanitise_dictation(raw: &str) -> String {
    let normalised = raw.replace("\r\n", "\n").replace('\r', "\n").replace('\t', " ");
    let mut cleaned = String::with_capacity(normalised.len().min(MAX_DICTATION_BYTES));
    for ch in normalised.chars() {
        if is_hidden_format_char(ch) {
            continue;
        }
        if ch.is_control() && ch != '\n' {
            continue;
        }
        if cleaned.len() + ch.len_utf8() > MAX_DICTATION_BYTES {
            break;
        }
        cleaned.push(ch);
    }
    cleaned.trim().to_owned()
}

pub(crate) fn prepare_question(raw: &str, existing_draft: &str) -> (String, bool) {
    let cleaned = sanitise_dictation(raw)
        .split_whitespace()
        .collect::<Vec<_>>()
        .join(" ");
    let draft = existing_draft.trim();
    if cleaned.is_empty() {
        return (draft.to_owned(), false);
    }
    if !draft.is_empty() {
        let combined = format!("{draft} {cleaned}");
        return (truncate_utf8(&combined, MAX_QUESTION_BYTES).to_owned(), false);
    }
    if cleaned.starts_with('/') {
        return (cleaned, false);
    }
    let auto_send = cleaned.chars().count() >= MIN_AUTOSEND_CHARS
        && cleaned.split_whitespace().count() >= MIN_AUTOSEND_WORDS;
    (cleaned, auto_send)
}

fn strip_markdown_links(line: &str) -> String {
    let mut out = String::with_capacity(line.len());
    let mut rest = line;
    while let Some(open) = rest.find('[') {
        let is_image = open > 0 && rest.as_bytes()[open - 1] == b'!';
        let prefix_end = if is_image { open - 1 } else { open };
        out.push_str(&rest[..prefix_end]);
        let after_open = &rest[open + 1..];
        if let Some(close) = after_open.find(']')
            && after_open[close + 1..].starts_with('(')
            && let Some(paren_end) = after_open[close + 2..].find(')')
        {
            out.push_str(&after_open[..close]);
            rest = &after_open[close + 2 + paren_end + 1..];
            continue;
        }
        if is_image {
            out.push('!');
        }
        out.push('[');
        rest = after_open;
    }
    out.push_str(rest);
    out
}

pub(crate) fn strip_markdown_for_speech(markdown: &str) -> String {
    let mut lines = Vec::new();
    for raw_line in markdown.lines() {
        let trimmed = raw_line.trim();
        if trimmed.starts_with("```") || trimmed.starts_with("~~~") {
            continue;
        }
        let mut line = trimmed;
        while let Some(rest) = line.strip_prefix('>') {
            line = rest.trim_start();
        }
        let hashes = line.bytes().take_while(|&b| b == b'#').count();
        if hashes > 0 && hashes <= 6 && line.as_bytes().get(hashes).is_some_and(|b| b.is_ascii_whitespace()) {
            line = line[hashes..].trim_start();
        }
        for bullet in ["- ", "* ", "+ "] {
            if let Some(rest) = line.strip_prefix(bullet) {
                line = rest.trim_start();
                break;
            }
        }
        let unlinked = strip_markdown_links(line);
        let plain = unlinked
            .replace("**", "")
            .replace("__", "")
            .replace("~~", "")
            .replace(['*', '_', '`'], "");
        let collapsed = plain.split_whitespace().collect::<Vec<_>>().join(" ");
        if !collapsed.is_empty() {
            lines.push(collapsed);
        }
    }
    let joined = lines.join("\n");
    let capped: String = joined.chars().take(MAX_SPEECH_CHARS).collect();
    capped.trim().to_owned()
}

pub(crate) fn prepare_speech(markdown: &str) -> Vec<String> {
    let plain = strip_markdown_for_speech(markdown);
    if plain.is_empty() {
        return Vec::new();
    }
    crate::reading::listen::split_text(&plain)
}

fn check_dictate_payload(p: &Value) -> Result<(), &'static str> {
    let url = p["url"].as_str().unwrap_or_default();
    let title = p["title"].as_str().unwrap_or_default();
    let is_private = p["private"].as_bool().unwrap_or(true);
    let presenting = p["presenting"].as_bool().unwrap_or(false);
    let sensitive_input = p["sensitive"].as_bool().unwrap_or(false);
    let capturing = p["capturing"].as_bool().unwrap_or(false);
    can_dictate(url, title, is_private, presenting, sensitive_input, capturing)
}

pub(crate) fn call(method: &str, p: &Value) -> Value {
    match method {
        "canDictate" => match check_dictate_payload(p) {
            Ok(()) => json!({"ok":true,"silenceMs":SILENCE_TIMEOUT_MS}),
            Err(message) => json!({"ok":false,"message":message}),
        },
        "prepareDictation" => match check_dictate_payload(p) {
            Ok(()) => {
                let text = sanitise_dictation(p["text"].as_str().unwrap_or_default());
                json!({"ok":true,"empty":text.is_empty(),"text":text})
            }
            Err(message) => json!({"ok":false,"message":message}),
        },
        "prepareQuestion" => {
            let raw = p["text"].as_str().unwrap_or_default();
            let draft = p["draft"].as_str().unwrap_or_default();
            let cleaned_empty = sanitise_dictation(raw).trim().is_empty();
            let (text, auto_send) = prepare_question(raw, draft);
            json!({"ok":true,"empty":cleaned_empty,"text":text,"autoSend":auto_send})
        }
        "prepareSpeech" => {
            let parts = prepare_speech(p["text"].as_str().unwrap_or_default());
            json!({"ok":true,"parts":parts})
        }
        _ => json!({"ok":false,"message":"Invalid voice request"}),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dictation_policy_refuses_private_presenting_sensitive_capturing_and_restricted_pages() {
        assert!(can_dictate("https://example.test/notes", "Notes", false, false, false, false).is_ok());
        assert!(can_dictate("http://127.0.0.1:8080/compose", "Compose", false, false, false, false).is_ok());

        assert!(can_dictate("https://example.test/notes", "Notes", true, false, false, false).is_err());
        assert!(can_dictate("https://example.test/notes", "Notes", false, true, false, false).is_err());
        assert!(can_dictate("https://example.test/notes", "Notes", false, false, true, false).is_err());
        assert!(can_dictate("https://example.test/notes", "Notes", false, false, false, true).is_err());

        for (url, title) in [
            ("about:settings", "Settings"),
            ("file:///Users/name/doc.html", "Local"),
            ("https://user:pass@example.test/compose", "Compose"),
            ("https://example.test/login", "Log in"),
            ("https://example.test/checkout", "Basket"),
            ("https://example.test/account/profile", "Account"),
            ("https://example.test/compose", "Sign in to continue"),
            ("https://paypal.com/home", "PayPal"),
            ("https://accounts.google.com/v3", "Google"),
        ] {
            assert!(
                can_dictate(url, title, false, false, false, false).is_err(),
                "expected refusal for {url} ({title})"
            );
        }
    }

    #[test]
    fn dictation_sanitises_control_chars_and_bounds_length() {
        let dirty = format!("  hello\x00\u{202e}\tworld\r\nsecond line  {}", "a".repeat(5000));
        let cleaned = sanitise_dictation(&dirty);
        assert!(!cleaned.contains('\x00'));
        assert!(!cleaned.contains('\u{202e}'));
        assert!(cleaned.starts_with("hello world\nsecond line"));
        assert!(cleaned.len() <= MAX_DICTATION_BYTES);
    }

    #[test]
    fn voice_question_gates_empty_short_slash_and_existing_drafts() {
        assert_eq!(prepare_question("   \x00 ", ""), ("".into(), false));
        assert_eq!(prepare_question("", "existing"), ("existing".into(), false));
        assert_eq!(prepare_question("Hello", ""), ("Hello".into(), false));
        assert_eq!(prepare_question("Test.", ""), ("Test.".into(), false));
        assert_eq!(prepare_question("/restyle navy", ""), ("/restyle navy".into(), false));
        assert_eq!(
            prepare_question("about tides", "Tell me"),
            ("Tell me about tides".into(), false)
        );
        assert_eq!(
            prepare_question("  What is the tide today?  ", ""),
            ("What is the tide today?".into(), true)
        );
    }

    #[test]
    fn speech_strips_markdown_and_splits_utterances() {
        let md = "# Tide table\n\n> Look at **High water** in [Harbour](https://example.test) and ![buoy](https://example.test/b.png).\n\n- Check `depth` at 08:00.\n```js\nignored();\n```\nSafe passage!";
        let stripped = strip_markdown_for_speech(md);
        assert_eq!(
            stripped,
            "Tide table\nLook at High water in Harbour and buoy.\nCheck depth at 08:00.\nignored();\nSafe passage!"
        );
        assert!(!stripped.contains("**"));
        assert!(!stripped.contains("https://"));
        assert!(!stripped.contains("```"));
        let parts = prepare_speech(md);
        assert!(!parts.is_empty());
        assert!(parts.iter().any(|p| p.contains("Safe passage!")));
    }

    #[test]
    fn voice_dispatch_validates_payloads() {
        let ok = call(
            "canDictate",
            &json!({"url":"http://127.0.0.1:8080/compose","title":"Compose","private":false,"presenting":false,"sensitive":false,"capturing":false}),
        );
        assert_eq!(ok["ok"], true);
        assert_eq!(ok["silenceMs"], SILENCE_TIMEOUT_MS);

        let denied = call(
            "prepareDictation",
            &json!({"url":"http://127.0.0.1:8080/compose","title":"Compose","private":false,"presenting":false,"sensitive":true,"capturing":false,"text":"secret"}),
        );
        assert_eq!(denied["ok"], false);

        let q = call("prepareQuestion", &json!({"text":"Explain the coastal tide","draft":""}));
        assert_eq!(q["ok"], true);
        assert_eq!(q["empty"], false);
        assert_eq!(q["autoSend"], true);
        assert_eq!(q["text"], "Explain the coastal tide");

        let s = call("prepareSpeech", &json!({"text":"**Clear** skies."}));
        assert_eq!(s["ok"], true);
        assert_eq!(s["parts"], json!(["Clear skies."]));
    }
}
