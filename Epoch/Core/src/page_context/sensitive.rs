/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

/// Guard against common credential formats in short owner-provided text.
/// A negative match still requires the usual user review before sharing.
pub(crate) fn sensitive_detail(text: &str) -> bool {
    let lower = text.to_ascii_lowercase();
    let suspect = [
        "password",
        "passcode",
        "card number",
        "credit card",
        "api_key",
        "api-key",
        "api key",
        "token",
        "bearer ",
        "private key",
        "secret key",
        "one-time code",
        "security code",
        "github_pat_",
        "ghp_",
        "gho_",
        "sk-proj-",
        "sk-ant-",
        "://",
    ];
    let mut digits = 0;
    text.is_empty()
        || text.chars().count() > 240
        || text
            .chars()
            .any(|c| c.is_control() || matches!(c, '<' | '>' | '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        || suspect.iter().any(|s| lower.contains(s))
        || lower
            .split(|ch: char| !ch.is_ascii_alphanumeric() && !matches!(ch, '-' | '_'))
            .any(|part| {
                matches!(part, "cvv" | "cvc" | "otp" | "pin")
                    || part.starts_with("sk-") && part.len() > 18
                    || part.len() >= 30 && part.bytes().any(|b| b.is_ascii_digit())
            })
        || text.bytes().any(|b| {
            if b.is_ascii_digit() {
                digits += 1;
            } else if b != b'-' && b != b' ' {
                digits = 0;
            }
            digits >= 13
        })
}
