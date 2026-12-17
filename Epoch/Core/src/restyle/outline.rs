/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Strict structural outline sanitizer for Restyle.
//! Only tag names, ids, classes, landmark roles, main colours, font sizes, and
//! the host name may cross to the model — never page text, form values, link
//! targets, other attributes, or URLs beyond the host.

use serde_json::{Map, Value, json};

pub(crate) const MAX_OUTLINE_BYTES: usize = 4096;
const MAX_NODES: usize = 80;
const MAX_COLORS: usize = 8;
const MAX_SIZES: usize = 8;
const MAX_CLASSES_PER_NODE: usize = 6;

const SKIP_TAGS: &[&str] = &[
    "script", "style", "noscript", "template", "iframe", "object", "embed", "link", "meta", "base",
    "title",
];

const LANDMARK_ROLES: &[&str] = &[
    "banner",
    "navigation",
    "main",
    "complementary",
    "contentinfo",
    "search",
    "region",
    "form",
    "article",
    "dialog",
];

fn safe_ident(raw: &str, max_len: usize) -> Option<String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() || trimmed.len() > max_len {
        return None;
    }
    trimmed
        .bytes()
        .all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-')
        .then(|| trimmed.to_owned())
}

fn safe_tag(raw: &str) -> Option<String> {
    let lower = raw.trim().to_ascii_lowercase();
    if lower.is_empty()
        || lower.len() > 32
        || SKIP_TAGS.contains(&lower.as_str())
        || !lower
            .bytes()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'-')
    {
        return None;
    }
    Some(lower)
}

fn safe_role(raw: &str) -> Option<&'static str> {
    let lower = raw.trim().to_ascii_lowercase();
    LANDMARK_ROLES.iter().copied().find(|&r| r == lower)
}

fn safe_host(raw: &str) -> Option<String> {
    let trimmed = raw.trim().trim_end_matches('.');
    if trimmed.is_empty()
        || trimmed.len() > 253
        || trimmed.contains(['/', '?', '#', '@', '\\'])
        || !trimmed
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'-' | b':' | b'[' | b']'))
    {
        return None;
    }
    Some(trimmed.to_ascii_lowercase())
}

fn normalize_color(raw: &str) -> Option<String> {
    let trimmed = raw.trim();
    if trimmed.is_empty() || trimmed.len() > 40 {
        return None;
    }
    if let Some(hex) = trimmed.strip_prefix('#') {
        if matches!(hex.len(), 3 | 4 | 6 | 8) && hex.bytes().all(|b| b.is_ascii_hexdigit()) {
            return Some(format!("#{}", hex.to_ascii_lowercase()));
        }
        return None;
    }
    let lower = trimmed.to_ascii_lowercase();
    if (lower.starts_with("rgb(") || lower.starts_with("rgba("))
        && lower.ends_with(')')
        && lower
            .bytes()
            .all(|b| b.is_ascii_digit() || matches!(b, b'r' | b'g' | b'b' | b'a' | b'(' | b')' | b',' | b'.' | b' '))
    {
        return Some(lower);
    }
    None
}

fn normalize_font_size(value: &Value) -> Option<String> {
    let px = match value {
        Value::Number(n) => n.as_f64()?,
        Value::String(s) => s.trim().strip_suffix("px")?.trim().parse::<f64>().ok()?,
        _ => return None,
    };
    if !px.is_finite() || !(1.0..=256.0).contains(&px) {
        return None;
    }
    if (px - px.round()).abs() < 0.05 {
        Some(format!("{}px", px.round() as i64))
    } else {
        Some(format!("{px:.1}px"))
    }
}

fn collect_color_list(raw: &Value) -> Vec<String> {
    let Some(arr) = raw.as_array() else {
        return Vec::new();
    };
    let mut out = Vec::new();
    for item in arr {
        if out.len() >= MAX_COLORS {
            break;
        }
        if let Some(c) = item.as_str().and_then(normalize_color)
            && !out.contains(&c)
        {
            out.push(c);
        }
    }
    out
}

pub(crate) fn build_outline(host: &str, raw_json: &str) -> Result<String, String> {
    let parsed: Value = serde_json::from_str(raw_json)
        .map_err(|_| "Could not read page structure.".to_owned())?;
    if parsed["sensitive"] == true {
        return Err(
            "Restyle isn’t available on pages with password, one-time-code or payment fields."
                .to_owned(),
        );
    }

    let clean_host = safe_host(host).unwrap_or_default();
    let mut bg_colors = collect_color_list(&parsed["colors"]["bg"]);
    let mut text_colors = collect_color_list(&parsed["colors"]["text"]);
    let mut font_sizes = Vec::new();
    if let Some(arr) = parsed["fontSizes"].as_array() {
        for item in arr {
            if font_sizes.len() >= MAX_SIZES {
                break;
            }
            if let Some(sz) = normalize_font_size(item)
                && !font_sizes.contains(&sz)
            {
                font_sizes.push(sz);
            }
        }
    }

    let mut nodes = Vec::new();
    if let Some(arr) = parsed["nodes"].as_array() {
        for raw_node in arr {
            if nodes.len() >= MAX_NODES {
                break;
            }
            let Some(obj) = raw_node.as_object() else {
                continue;
            };
            let Some(tag) = obj.get("tag").and_then(Value::as_str).and_then(safe_tag) else {
                continue;
            };
            let mut clean = Map::new();
            clean.insert("tag".into(), Value::String(tag));
            if let Some(id) = obj
                .get("id")
                .and_then(Value::as_str)
                .and_then(|s| safe_ident(s, 64))
            {
                clean.insert("id".into(), Value::String(id));
            }
            if let Some(classes_raw) = obj.get("classes").and_then(Value::as_array) {
                let mut classes = Vec::new();
                for c in classes_raw {
                    if classes.len() >= MAX_CLASSES_PER_NODE {
                        break;
                    }
                    if let Some(valid) = c.as_str().and_then(|s| safe_ident(s, 48))
                        && !classes.contains(&valid)
                    {
                        classes.push(valid);
                    }
                }
                if !classes.is_empty() {
                    clean.insert(
                        "classes".into(),
                        Value::Array(classes.into_iter().map(Value::String).collect()),
                    );
                }
            }
            if let Some(role) = obj
                .get("role")
                .and_then(Value::as_str)
                .and_then(safe_role)
            {
                clean.insert("role".into(), Value::String(role.to_owned()));
            }
            if let Some(bg) = obj
                .get("bg")
                .and_then(Value::as_str)
                .and_then(normalize_color)
            {
                if bg_colors.len() < MAX_COLORS && !bg_colors.contains(&bg) {
                    bg_colors.push(bg.clone());
                }
                clean.insert("bg".into(), Value::String(bg));
            }
            if let Some(fg) = obj
                .get("color")
                .and_then(Value::as_str)
                .and_then(normalize_color)
            {
                if text_colors.len() < MAX_COLORS && !text_colors.contains(&fg) {
                    text_colors.push(fg.clone());
                }
                clean.insert("color".into(), Value::String(fg));
            }
            if let Some(sz) = obj.get("fontSize").and_then(normalize_font_size) {
                if font_sizes.len() < MAX_SIZES && !font_sizes.contains(&sz) {
                    font_sizes.push(sz.clone());
                }
                clean.insert("fontSize".into(), Value::String(sz));
            }
            nodes.push(Value::Object(clean));
        }
    }

    loop {
        let payload = json!({
            "host": clean_host,
            "colors": { "bg": bg_colors, "text": text_colors },
            "fontSizes": font_sizes,
            "nodes": nodes,
        });
        let serialized = payload.to_string();
        if serialized.len() <= MAX_OUTLINE_BYTES {
            return Ok(serialized);
        }
        if !nodes.is_empty() {
            nodes.pop();
        } else if !font_sizes.is_empty() {
            font_sizes.pop();
        } else if !bg_colors.is_empty() {
            bg_colors.pop();
        } else if !text_colors.is_empty() {
            text_colors.pop();
        } else {
            return Err("Page structural outline exceeds size limit.".to_owned());
        }
    }
}
