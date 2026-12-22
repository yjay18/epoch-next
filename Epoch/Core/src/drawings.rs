/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{
    notes, notes_image,
    storage::{self, Store},
};
use base64::{Engine, engine::general_purpose::STANDARD};
use serde_json::{Value, json};
use std::{
    io,
    time::{SystemTime, UNIX_EPOCH},
};

pub const MAIN: &str = "ca11ab1e00000000";
const BOARDS: &str = "b0a4d5b0a4d50000";
const PENDING: &str = "docs/drawings/pending-save.json";
const PREFERENCES: &str = "docs/drawings/preferences.json";
const LIMIT: usize = 4 * 1024 * 1024;
const DRAFT_LIMIT: usize = LIMIT * 2 + 8192;

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, message)
}

pub(crate) fn valid_id_str(id: &str) -> bool {
    id.len() == 16 && id.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

pub fn path(id: &Value) -> io::Result<String> {
    let id = id
        .as_str()
        .filter(|id| valid_id_str(id))
        .ok_or_else(|| invalid("Invalid drawing ID"))?;
    Ok(format!("docs/drawings/{id}.json"))
}

pub(crate) fn draft_path(id: &Value) -> io::Result<String> {
    let id = id
        .as_str()
        .filter(|id| valid_id_str(id))
        .ok_or_else(|| invalid("Invalid drawing ID"))?;
    Ok(format!("docs/drawings/drafts/{id}.json"))
}

pub fn load(store: &Store, id: &Value) -> io::Result<Value> {
    let file = path(id)?;
    let valid = |d: &Value| d["id"] == *id && d["updatedAt"].is_u64() && d["scene"]["elements"].is_array();
    if let Some(record) = store.read_json(&file)?.filter(valid) {
        return Ok(record);
    }
    if store.resolve(&file)?.is_file() {
        for index in 1..=store.max_backups() {
            if let Some(record) = store.read_json(&format!("{file}.bak.{index}"))?.filter(valid) {
                store.write_json_with(&file, &record, |_| false)?;
                return Ok(record);
            }
        }
    }
    Err(invalid("Drawing not found"))
}

fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

pub fn create(store: &Store, id: &Value) -> io::Result<Value> {
    let file = path(id)?;
    if store.resolve(&file)?.try_exists()? {
        return load(store, id);
    }
    let at = now();
    let drawing = json!({"id": id, "createdAt": at, "updatedAt": at, "scene": {"v":2,"paper":"white","elements":[]}});
    store.write_json(&file, &drawing)?;
    Ok(drawing)
}

pub fn list(store: &Store) -> io::Result<Vec<Value>> {
    let entries = match std::fs::read_dir(store.resolve("docs/drawings")?) {
        Ok(entries) => entries,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(error) => return Err(error),
    };
    let mut drawings = Vec::new();
    for entry in entries {
        let name = entry?.file_name();
        if let Some(id_str) = name.to_str().and_then(|name| name.strip_suffix(".json")) {
            let id = json!(id_str);
            if path(&id).is_ok() {
                match load(store, &id) {
                    Ok(drawing) => drawings.push(drawing),
                    Err(error) => eprintln!("Skipping unreadable drawing {id_str}: {error}"),
                }
            }
        }
    }
    drawings.sort_by_key(|d| std::cmp::Reverse(d["updatedAt"].as_u64()));
    Ok(drawings)
}

fn number(value: &Value, min: f64, max: f64) -> bool {
    value.as_f64().is_some_and(|n| (min..=max).contains(&n))
}

fn element_id(value: &Value) -> Option<&str> {
    value.as_str().filter(|id| element_id_str(id))
}

pub(crate) fn element_id_str(id: &str) -> bool {
    id.len() == 8 && id.bytes().all(|b| b.is_ascii_digit() || b.is_ascii_lowercase())
}

pub(crate) fn valid_font(font: &str) -> bool {
    matches!(font, "hand" | "sans" | "mono" | "serif" | "dots" | "round")
}

pub(crate) fn valid_colour(colour: &str) -> bool {
    matches!(
        colour,
        "ink"
            | "muted"
            | "accent"
            | "blue"
            | "green"
            | "red"
            | "yellow"
            | "purple"
            | "pink"
            | "teal"
            | "orange"
            | "brown"
    ) || (colour.len() == 7 && colour.starts_with('#') && colour.bytes().skip(1).all(|b| b.is_ascii_hexdigit()))
}

pub(crate) fn valid_link(value: &str) -> bool {
    if value.is_empty()
        || value.encode_utf16().count() > 2048
        || value.chars().any(|c| c.is_whitespace() || c == '\\' || c.is_control())
    {
        return false;
    }
    if let Some(rest) = value.strip_prefix("epoch://").or_else(|| value.strip_prefix("dot://")) {
        if let Some(id) = rest.strip_prefix("docs/") {
            return notes::valid_id(id);
        }
        if let Some(draw_rest) = rest.strip_prefix("draw/") {
            return match draw_rest.split_once('#') {
                Some((id, el)) => notes::valid_id(id) && element_id_str(el),
                None => notes::valid_id(draw_rest),
            };
        }
        return false;
    }
    let Some((scheme, rest)) = value.split_once("://") else {
        return false;
    };
    if !(scheme.eq_ignore_ascii_case("http") || scheme.eq_ignore_ascii_case("https")) {
        return false;
    }
    if rest.is_empty() || rest.starts_with('/') {
        return false;
    }
    url::Url::parse(value).is_ok_and(|url| {
        url.host_str().is_some_and(|host| !host.is_empty()) && url.username().is_empty() && url.password().is_none()
    })
}

fn valid_rich(value: &Value) -> bool {
    let Some(blocks) = value.as_array() else {
        return false;
    };
    if blocks.is_empty() || blocks.len() > 5000 {
        return false;
    }
    let mut run_count = 0usize;
    let mut utf16_len = 0usize;
    for block in blocks {
        let Some(obj) = block.as_object() else {
            return false;
        };
        if obj
            .keys()
            .any(|k| !matches!(k.as_str(), "style" | "list" | "done" | "indent" | "runs"))
        {
            return false;
        }
        if obj.get("style").is_some_and(|v| {
            !v.as_str()
                .is_some_and(|s| matches!(s, "title" | "heading" | "subheading" | "body" | "caption"))
        }) {
            return false;
        }
        let list = obj.get("list");
        if list.is_some_and(|v| !v.as_str().is_some_and(|l| matches!(l, "bullet" | "number" | "check"))) {
            return false;
        }
        if obj
            .get("indent")
            .is_some_and(|v| list.is_none() || !v.as_u64().is_some_and(|n| (1..=4).contains(&n)))
        {
            return false;
        }
        if obj
            .get("done")
            .is_some_and(|v| list.and_then(Value::as_str) != Some("check") || !v.is_boolean())
        {
            return false;
        }
        let Some(runs) = obj.get("runs").and_then(Value::as_array) else {
            return false;
        };
        for run in runs {
            run_count += 1;
            if run_count > 5000 {
                return false;
            }
            let Some(robj) = run.as_object() else {
                return false;
            };
            if robj.keys().any(|k| {
                !matches!(
                    k.as_str(),
                    "text" | "b" | "i" | "u" | "strike" | "hl" | "colour" | "scale" | "font" | "link"
                )
            }) {
                return false;
            }
            let Some(text) = robj.get("text").and_then(Value::as_str) else {
                return false;
            };
            if text.is_empty() || text.contains(['\n', '\0']) {
                return false;
            }
            utf16_len += text.encode_utf16().count();
            if utf16_len > 5000 {
                return false;
            }
            if ["b", "i", "u", "strike"]
                .into_iter()
                .any(|k| robj.get(k).is_some_and(|v| !v.is_boolean()))
            {
                return false;
            }
            if ["hl", "colour"]
                .into_iter()
                .any(|k| robj.get(k).is_some_and(|v| !v.as_str().is_some_and(valid_colour)))
            {
                return false;
            }
            if robj.get("scale").is_some_and(|v| !number(v, 0.25, 8.0)) {
                return false;
            }
            if robj.get("font").is_some_and(|v| !v.as_str().is_some_and(valid_font)) {
                return false;
            }
            if robj.get("link").is_some_and(|v| !v.as_str().is_some_and(valid_link)) {
                return false;
            }
        }
    }
    true
}

fn valid_card(card: &Value) -> bool {
    let text_ok = |field: &str, max| {
        card.get(field).is_none_or(|value| {
            value
                .as_str()
                .is_some_and(|s| s.encode_utf16().count() <= max && !s.contains('\0'))
        })
    };
    card["title"].is_string()
        && text_ok("title", 200)
        && text_ok("sub", 400)
        && card.get("shot").is_none_or(|value| {
            value
                .as_str()
                .and_then(notes::strip_asset_prefix)
                .is_some_and(notes::valid_asset)
        })
        && match card["kind"].as_str() {
            Some("draw" | "note") => path(&card["id"]).is_ok(),
            Some("link" | "clip") => card["url"].as_str().is_some_and(|url| {
                url.encode_utf16().count() <= 2048
                    && url.split_once("://").is_some_and(|(scheme, _)| {
                        scheme.eq_ignore_ascii_case("https") || scheme.eq_ignore_ascii_case("http")
                    })
                    && !url.chars().any(char::is_control)
            }),
            _ => false,
        }
}

pub(crate) fn check_elements(value: &Value) -> io::Result<()> {
    let elements = value
        .as_array()
        .filter(|e| e.len() <= 5000)
        .ok_or_else(|| invalid("Invalid drawing elements"))?;
    let mut ids = std::collections::HashSet::new();
    for element in elements {
        let kind = element["type"].as_str().unwrap_or_default();
        let id = element_id(&element["id"]);
        let bounded = |key: &str, low, high| element.get(key).is_none_or(|value| number(value, low, high));
        if id.is_none()
            || !ids.insert(id)
            || !matches!(
                kind,
                "pen"
                    | "line"
                    | "arrow"
                    | "text"
                    | "image"
                    | "card"
                    | "rect"
                    | "ellipse"
                    | "diamond"
                    | "triangle"
                    | "hexagon"
                    | "star"
                    | "cloud"
                    | "pill"
                    | "para"
                    | "document"
                    | "cylinder"
                    | "sticky"
                    | "frame"
            )
            || !["x", "y"].iter().all(|key| number(&element[*key], -1e9, 1e9))
            || !["w", "h"].iter().all(|key| number(&element[*key], 0., 1e9))
            || !bounded("k", 1e-9, 1e9)
            || !bounded("size", 1e-7, 1e9)
            || !bounded("op", 0.05, 1.)
            || !bounded("r", -std::f64::consts::PI, std::f64::consts::PI)
            || element.get("text").is_some_and(|v| {
                v.as_str()
                    .is_none_or(|s| s.encode_utf16().count() > 5000 || s.contains('\0'))
            })
            || element.get("font").is_some_and(|v| !v.as_str().is_some_and(valid_font))
            || element.get("link").is_some_and(|v| !v.as_str().is_some_and(valid_link))
            || element.get("lh").is_some_and(|v| {
                element.get("text").and_then(Value::as_str).is_none_or(str::is_empty)
                    || !v.as_f64().is_some_and(|n| [1.0, 1.25, 1.5, 2.0].contains(&n))
            })
            || element.get("rich").is_some_and(|v| {
                element.get("text").and_then(Value::as_str).is_none_or(str::is_empty)
                    || matches!(kind, "frame" | "card" | "image" | "pen")
                    || !valid_rich(v)
            })
            || kind == "text" && element["text"].as_str().is_none_or(str::is_empty)
            || kind == "image"
                && !element["ref"]
                    .as_str()
                    .and_then(notes::strip_asset_prefix)
                    .is_some_and(notes::valid_asset)
            || kind == "card" && !valid_card(&element["card"])
            || ["a", "b", "g"]
                .iter()
                .any(|key| element.get(key).is_some_and(|v| element_id(v).is_none()))
        {
            return Err(invalid("Invalid drawing element"));
        }
        if matches!(kind, "pen" | "line" | "arrow") {
            let limits = if kind == "pen" { 2..=40000 } else { 4..=200 };
            if element["points"].as_array().is_none_or(|p| {
                !limits.contains(&p.len()) || p.len() % 2 != 0 || !p.iter().all(|n| number(n, -1e9, 1e9))
            }) {
                return Err(invalid("Invalid drawing points"));
            }
        }
    }
    Ok(())
}

pub const EXPORT_PNG_BYTES: usize = 48 * 1024 * 1024;

fn png(data: &str) -> io::Result<Vec<u8>> {
    png_with_limit(data, notes_image::MAX_BYTES)
}

pub(crate) fn png_with_limit(data: &str, limit: usize) -> io::Result<Vec<u8>> {
    let data = data
        .strip_prefix("data:image/png;base64,")
        .filter(|s| s.len() <= limit.div_ceil(3) * 4)
        .ok_or_else(|| invalid("Invalid PNG"))?;
    let bytes = STANDARD.decode(data).map_err(|_| invalid("Invalid PNG"))?;
    match notes_image::strip_with_limit(&bytes, limit)? {
        ("png", bytes) => Ok(bytes),
        _ => Err(invalid("Invalid PNG")),
    }
}

fn finish_save(store: &Store, pending: &Value) -> io::Result<()> {
    let drawing = &pending["drawing"];
    let file = path(&drawing["id"])?;
    let asset = drawing["preview"]
        .as_str()
        .and_then(notes::strip_asset_prefix)
        .filter(|s| notes::valid_asset(s) && s.ends_with(".png"))
        .ok_or_else(|| invalid("Invalid pending drawing preview"))?;
    let asset_path = format!("docs/assets/{asset}");
    if !store.resolve(&asset_path)?.is_file() {
        let bytes = png(pending["image"].as_str().unwrap_or_default())?;
        store.write_bytes_no_backup(&asset_path, &bytes)?;
    }
    if store.read_json(&file)?.as_ref() != Some(drawing) {
        store.write_json(&file, drawing)?;
    }
    store.remove(PENDING)
}

pub(crate) fn recover(store: &Store) -> io::Result<()> {
    match store.read_json(PENDING)? {
        Some(pending) => finish_save(store, &pending),
        None if store.resolve(PENDING)?.try_exists()? => Err(invalid("Cannot read pending drawing save")),
        None => Ok(()),
    }
}

pub(crate) fn title(store: &Store, id: &Value) -> io::Result<String> {
    Ok(notes::drawing_title(store, id)?.unwrap_or_else(|| {
        if id == MAIN {
            "Canvas"
        } else if id == BOARDS {
            "Boards"
        } else {
            "Drawing"
        }
        .into()
    }))
}

fn default_preferences() -> Value {
    json!({
        "libraryOpen": false,
        "libraryFolded": false,
        "librarySections": {},
        "toolLock": false,
        "minimap": false,
        "recentShapes": []
    })
}

fn valid_pref_key(s: &str) -> bool {
    !s.is_empty() && s.len() <= 40 && !s.chars().any(char::is_control)
}

pub(crate) fn read_preferences(store: &Store) -> io::Result<Value> {
    let mut out = default_preferences();
    let Some(saved) = store.read_json(PREFERENCES)? else {
        return Ok(out);
    };
    if let Some(obj) = saved.as_object() {
        for key in ["libraryOpen", "libraryFolded", "toolLock", "minimap"] {
            if let Some(v) = obj.get(key).and_then(Value::as_bool) {
                out[key] = json!(v);
            }
        }
        if let Some(sections) = obj.get("librarySections").and_then(Value::as_object) {
            let mut clean = serde_json::Map::new();
            for (k, v) in sections.iter().take(32) {
                if valid_pref_key(k) && v.is_boolean() {
                    clean.insert(k.clone(), v.clone());
                }
            }
            out["librarySections"] = Value::Object(clean);
        }
        if let Some(recent) = obj.get("recentShapes").and_then(Value::as_array) {
            let clean: Vec<_> = recent
                .iter()
                .filter_map(|v| v.as_str().filter(|s| valid_pref_key(s)).map(|s| json!(s)))
                .take(16)
                .collect();
            out["recentShapes"] = json!(clean);
        }
    }
    Ok(out)
}

fn update_preferences(store: &Store, p: &Value) -> io::Result<Value> {
    let mut prefs = read_preferences(store)?;
    let Some(obj) = p.as_object() else {
        return Ok(prefs);
    };
    let mut changed = false;
    for key in ["libraryOpen", "libraryFolded", "toolLock", "minimap"] {
        if let Some(v) = obj.get(key) {
            let b = v.as_bool().ok_or_else(|| invalid("Invalid drawing preference"))?;
            prefs[key] = json!(b);
            changed = true;
        }
    }
    if let Some(sections) = obj.get("librarySections") {
        let map = sections
            .as_object()
            .filter(|m| m.len() <= 32 && m.iter().all(|(k, v)| valid_pref_key(k) && v.is_boolean()))
            .ok_or_else(|| invalid("Invalid drawing sections"))?;
        prefs["librarySections"] = Value::Object(map.clone());
        changed = true;
    }
    if let Some(recent) = obj.get("recentShapes") {
        let list = recent
            .as_array()
            .filter(|a| a.len() <= 16 && a.iter().all(|v| v.as_str().is_some_and(valid_pref_key)))
            .ok_or_else(|| invalid("Invalid recent shapes"))?;
        prefs["recentShapes"] = Value::Array(list.clone());
        changed = true;
    }
    if changed {
        store.write_json(PREFERENCES, &prefs)?;
    }
    Ok(prefs)
}

pub(crate) struct ChatDrawingSummary {
    pub(crate) host: String,
    pub(crate) text: String,
    pub(crate) draft: String,
    pub(crate) partial: bool,
}

fn element_rich_summary(el: &Value) -> String {
    if let Some(blocks) = el.get("rich").and_then(Value::as_array) {
        let mut lines = Vec::with_capacity(blocks.len());
        for block in blocks {
            let mut line = String::new();
            if let Some(indent) = block.get("indent").and_then(Value::as_u64) {
                line.push_str(&"  ".repeat(indent as usize));
            }
            if let Some(list) = block.get("list").and_then(Value::as_str) {
                line.push_str(match list {
                    "check" if block.get("done").and_then(Value::as_bool) == Some(true) => "- [x] ",
                    "check" => "- [ ] ",
                    "number" => "1. ",
                    _ => "- ",
                });
            }
            if let Some(runs) = block.get("runs").and_then(Value::as_array) {
                for run in runs {
                    if let Some(text) = run.get("text").and_then(Value::as_str) {
                        if let Some(link) = run.get("link").and_then(Value::as_str) {
                            line.push_str(&format!("[{text}]({link})"));
                        } else {
                            line.push_str(text);
                        }
                    }
                }
            }
            lines.push(line);
        }
        return lines.join("\n").replace('\0', "");
    }
    el["text"].as_str().unwrap_or_default().replace('\0', "")
}

pub(crate) fn summary_for_chat(store: &Store, p: &Value) -> io::Result<ChatDrawingSummary> {
    let action = p["action"].as_str().ok_or_else(|| invalid("Action unavailable"))?;
    let draft = match action {
        "clean" => {
            "Redraw the selected elements as a clean diagram with the same meaning. Replace them with tidy shapes, short labels and connected arrows."
        }
        "expand" => "Add the missing next steps or parts beside the selection and connect them.",
        "critique" => {
            "Review the selection for anything unclear, missing or inconsistent. Answer in chat and don't edit the board."
        }
        "html" => "Write one self-contained HTML page that implements the selected sketch, and reply with the code.",
        _ => return Err(invalid("Action unavailable")),
    };
    let drawing = load(store, &p["id"])?;
    let elements = drawing["scene"]["elements"]
        .as_array()
        .ok_or_else(|| invalid("Invalid drawing"))?;
    if elements.is_empty() {
        return Err(invalid("Invalid selection"));
    }
    let known: std::collections::HashSet<&str> = elements.iter().filter_map(|e| e["id"].as_str()).collect();
    let selected: Option<std::collections::HashSet<&str>> = match p.get("ids") {
        None | Some(Value::Null) => None,
        Some(Value::Array(arr)) if arr.len() <= 500 => {
            if arr.is_empty() {
                None
            } else {
                let mut set = std::collections::HashSet::with_capacity(arr.len());
                for item in arr {
                    let s = item
                        .as_str()
                        .filter(|s| known.contains(s))
                        .ok_or_else(|| invalid("Invalid selection"))?;
                    set.insert(s);
                }
                Some(set)
            }
        }
        _ => return Err(invalid("Invalid selection")),
    };

    let labels: std::collections::HashMap<&str, String> = elements
        .iter()
        .filter_map(|e| {
            let id = e["id"].as_str()?;
            let raw = element_rich_summary(e);
            let short = raw.lines().next().unwrap_or_default().trim();
            let card_title = e["card"]["title"].as_str().unwrap_or_default().trim();
            let picked = if !short.is_empty() { short } else { card_title };
            (!picked.is_empty()).then(|| (id, picked.chars().take(60).collect()))
        })
        .collect();

    let host = title(store, &p["id"])?;
    let scope = if selected.is_some() {
        "selection"
    } else {
        "whole drawing"
    };
    let filtered: Vec<&Value> = elements
        .iter()
        .filter(|e| {
            selected
                .as_ref()
                .is_none_or(|set| e["id"].as_str().is_some_and(|id| set.contains(id)))
        })
        .collect();
    let total = filtered.len();
    let mut text = format!("Drawing: {host} ({scope}, {total} elements)\n");
    let mut partial = selected.is_some() && total < elements.len();
    const MAX_SUMMARY_BYTES: usize = 16 * 1024;

    for (idx, el) in filtered.iter().enumerate() {
        if idx >= 400 {
            partial = true;
            break;
        }
        let kind = el["type"].as_str().unwrap_or("element");
        let eid = el["id"].as_str().unwrap_or("");
        let x = el["x"].as_f64().unwrap_or(0.0).round() as i64;
        let y = el["y"].as_f64().unwrap_or(0.0).round() as i64;
        let w = el["w"].as_f64().unwrap_or(0.0).round() as i64;
        let h = el["h"].as_f64().unwrap_or(0.0).round() as i64;
        let mut line = format!("- {kind} [{eid}] at ({x}, {y}) {w}x{h}");
        if let Some(a) = el["a"].as_str() {
            let target = labels.get(a).map_or(a, String::as_str);
            line.push_str(&format!(" from \"{target}\""));
        }
        if let Some(b) = el["b"].as_str() {
            let target = labels.get(b).map_or(b, String::as_str);
            line.push_str(&format!(" -> \"{target}\""));
        }
        let body = element_rich_summary(el);
        if !body.is_empty() {
            let single = body.replace('\n', " / ");
            line.push_str(&format!(": \"{single}\""));
        }
        if let Some(link) = el["link"].as_str() {
            line.push_str(&format!(" link({link})"));
        }
        if kind == "card"
            && let Some(card_title) = el["card"]["title"].as_str()
        {
            let ck = el["card"]["kind"].as_str().unwrap_or("card");
            line.push_str(&format!(" card[{ck}: {card_title}]"));
        }
        line.push('\n');
        if text.len() + line.len() > MAX_SUMMARY_BYTES {
            partial = true;
            break;
        }
        text.push_str(&line);
    }

    Ok(ChatDrawingSummary {
        host,
        text,
        draft: draft.to_owned(),
        partial,
    })
}

pub(crate) fn validate_scene(scene: &Value) -> io::Result<()> {
    check_elements(&scene["elements"])?;
    if !matches!(scene["v"].as_u64(), Some(1 | 2))
        || scene
            .get("paper")
            .is_some_and(|p| !matches!(p.as_str(), Some("white" | "look")))
    {
        return Err(invalid("Invalid drawing scene"));
    }
    for (key, dimensions) in [
        ("camera", &[("z", 1e-3, 1e5)][..]),
        ("cover", &[("w", 1e-12, 1e9), ("h", 1e-12, 1e9)][..]),
    ] {
        if let Some(bounds) = scene.get(key)
            && (!number(&bounds["x"], -1e9, 1e9)
                || !number(&bounds["y"], -1e9, 1e9)
                || !dimensions
                    .iter()
                    .all(|(field, min, max)| number(&bounds[*field], *min, *max)))
        {
            return Err(invalid("Invalid drawing view"));
        }
    }
    Ok(())
}

pub(crate) fn save_validated_scene(
    store: &Store,
    id: &Value,
    scene: &Value,
    expected: Option<&Value>,
    preview: Option<&str>,
) -> io::Result<Option<Value>> {
    let mut drawing = load(store, id)?;
    if let Some(exp) = expected
        && *exp != drawing["updatedAt"]
    {
        return Ok(None);
    }
    validate_scene(scene)?;
    drawing["scene"] = scene.clone();
    if drawing["scene"]["paper"].is_null() {
        drawing["scene"]["paper"] = json!(if scene["v"] == 1 { "look" } else { "white" });
    }
    drawing["updatedAt"] = json!(now().max(drawing["updatedAt"].as_u64().unwrap_or_default().saturating_add(1)));
    if serde_json::to_vec(&drawing)?.len() > LIMIT {
        return Err(invalid("Drawing is too large"));
    }
    if let Some(preview) = preview.filter(|s| !s.is_empty()) {
        png(preview)?;
        drawing["preview"] = json!(format!("epoch-asset:{}", notes::new_asset_name(store, "png")?));
        let pending = json!({"drawing":drawing,"image":preview});
        store.write_bytes_no_backup(PENDING, &serde_json::to_vec(&pending)?)?;
        finish_save(store, &pending)?;
    } else {
        store.write_json(&path(id)?, &drawing)?;
    }
    Ok(Some(drawing))
}

pub(crate) fn load_draft(store: &Store, id: &Value) -> io::Result<Option<Value>> {
    let file = draft_path(id)?;
    let Some(bytes) = storage::read_bytes(store, &file, DRAFT_LIMIT)? else {
        return Ok(None);
    };
    let parsed = serde_json::from_slice::<Value>(&bytes)
        .ok()
        .filter(|d| d["before"]["elements"].is_array() && d["after"]["elements"].is_array());
    Ok(parsed)
}

pub(crate) fn has_draft(store: &Store, id: &Value) -> bool {
    load_draft(store, id).ok().flatten().is_some()
}

pub(crate) fn remove_draft(store: &Store, id: &Value) -> io::Result<()> {
    store.remove(&draft_path(id)?)
}

pub(crate) fn save_draft(store: &Store, id: &Value, before: &Value, after: &Value) -> io::Result<()> {
    let file = draft_path(id)?;
    let bytes = serde_json::to_vec(&json!({"before": before, "after": after}))?;
    if bytes.len() > DRAFT_LIMIT {
        return Err(invalid("Drawing is too large"));
    }
    store.write_bytes_no_backup(&file, &bytes)
}

pub(crate) fn ai_edit_board(
    store: &Store,
    id: &Value,
    edit_fn: impl FnOnce(&Value) -> io::Result<Value>,
) -> io::Result<Value> {
    let old = if id == MAIN {
        create(store, id)?
    } else {
        load(store, id)?
    };
    let had = load_draft(store, id)?;
    let next_scene = edit_fn(&old["scene"])?;
    let saved = save_validated_scene(store, id, &next_scene, Some(&old["updatedAt"]), None)?
        .ok_or_else(|| invalid("Drawing changed. Your edits are kept"))?;
    let before = had.as_ref().map_or(&old["scene"], |d| &d["before"]);
    save_draft(store, id, before, &saved["scene"])?;
    Ok(saved)
}

pub(crate) fn resolve_draft(store: &Store, id: &Value, what: &str) -> io::Result<bool> {
    if !matches!(what, "keep" | "undo") {
        return Err(invalid("Invalid drawing"));
    }
    let _ = draft_path(id)?;
    let Some(draft) = load_draft(store, id)? else {
        return Ok(false);
    };
    if what == "undo" {
        let now_drawing = load(store, id)?;
        let mut scene = now_drawing["scene"].clone();
        let empty = Vec::new();
        let base = draft["after"]["elements"].as_array().unwrap_or(&empty);
        let mine = now_drawing["scene"]["elements"].as_array().unwrap_or(&empty);
        let theirs = draft["before"]["elements"].as_array().unwrap_or(&empty);
        scene["elements"] = Value::Array(crate::chat::board_tools::merge_elements(base, mine, theirs));
        if crate::chat::board_tools::json_same_opt(now_drawing["scene"].get("cover"), draft["after"].get("cover")) {
            if let Some(obj) = scene.as_object_mut() {
                match draft["before"].get("cover") {
                    Some(c) if !c.is_null() => {
                        obj.insert("cover".into(), c.clone());
                    }
                    _ => {
                        obj.remove("cover");
                    }
                }
            }
        }
        save_validated_scene(store, id, &scene, Some(&now_drawing["updatedAt"]), None)?
            .ok_or_else(|| invalid("Drawing changed. Your edits are kept"))?;
    }
    remove_draft(store, id)?;
    Ok(true)
}

pub fn call(store: &Store, method: &str, p: &Value) -> io::Result<Value> {
    notes::recover(store)?;
    let id = &p["id"];
    let library = "docs/drawings/library.json";
    let mut reply = json!({"ok":true});
    match method {
        "get" => {
            let mut drawing = if id == MAIN {
                create(store, id)?
            } else {
                load(store, id)?
            };
            if drawing["scene"]["v"] == 1 && drawing["scene"]["paper"].is_null() {
                drawing["scene"]["paper"] = json!("look");
            }
            if let Some(title) = notes::drawing_title(store, id)? {
                reply["title"] = json!(title);
            }
            reply["drawing"] = drawing;
            reply["main"] = json!(id == MAIN);
            reply["board"] = json!(id == BOARDS);
            reply["draft"] = json!(has_draft(store, id));
            reply["preferences"] = read_preferences(store)?;
            reply["symbols"] = serde_json::from_str(include_str!("draw-symbols.json"))?;
        }
        "draft" => {
            let what = p["what"].as_str().ok_or_else(|| invalid("Invalid drawing"))?;
            reply["resolved"] = json!(resolve_draft(store, id, what)?);
        }
        "preferences" => {
            reply["preferences"] = update_preferences(store, p)?;
        }
        "create" => {
            let start = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap_or_default()
                .as_nanos() as u64;
            for sequence in start.. {
                let id = json!(format!("{sequence:016x}"));
                if !store.resolve(&path(&id)?)?.try_exists()? {
                    create(store, &id)?;
                    return Ok(json!({"ok":true,"id":id}));
                }
            }
        }
        "save" => {
            let Some(drawing) =
                save_validated_scene(store, id, &p["scene"], Some(&p["expected"]), p["preview"].as_str())?
            else {
                return Ok(json!({"ok":false,"error":"conflict","message":"Drawing changed. Your edits are kept"}));
            };
            reply["updatedAt"] = drawing["updatedAt"].clone();
        }
        "list" | "card-sources" => {
            let mut rows = Vec::new();
            for drawing in list(store)? {
                let id = &drawing["id"];
                let title = title(store, id)?;
                rows.push(json!({"id":id, "ref":id, "preview":drawing["preview"], "paper":drawing["scene"]["paper"], "title":title}));
            }
            reply["drawings"] = json!(rows);
            if method == "card-sources" {
                let notes = notes::call(store, "list", &Value::Null)?;
                reply["notes"] = json!(
                    notes["docs"]
                        .as_array()
                        .into_iter()
                        .flatten()
                        .filter(|doc| doc["drawing"].is_null())
                        .map(|doc| json!({"ref":doc["id"], "title":doc["title"]}))
                        .collect::<Vec<_>>()
                );
                reply["tabs"] = json!([]);
            }
        }
        "card-add" => {
            let reference = &p["ref"];
            reply["card"] = match p["kind"].as_str() {
                Some("draw") => {
                    let drawing = load(store, reference)?;
                    let mut card =
                        json!({"kind":"draw","id":reference,"title":title(store, reference)?,"sub":"Drawing"});
                    if drawing["preview"].is_string() {
                        card["shot"] = drawing["preview"].clone();
                    }
                    card
                }
                Some("note") => {
                    let note = notes::call(store, "get", &json!({"id":reference}))?;
                    let doc = &note["doc"];
                    if doc.is_null() || doc["kind"] == "drawing" {
                        return Err(invalid("Note not found"));
                    }
                    json!({"kind":"note","id":reference,"title":doc["title"],
                        "sub":doc["markdown"].as_str().unwrap_or_default().chars().take(200).collect::<String>()})
                }
                _ => return Err(invalid("Invalid card source")),
            };
        }
        "library" => reply["library"] = store.read_json(library)?.unwrap_or_default()["items"].clone(),
        "library-save" => {
            let items = p["list"]
                .as_array()
                .filter(|items| items.len() <= 60)
                .ok_or_else(|| invalid("Invalid library"))?;
            for item in items {
                if item["name"].as_str().is_none_or(|s| s.encode_utf16().count() > 60)
                    || item["elements"].as_array().is_none_or(Vec::is_empty)
                {
                    return Err(invalid("Invalid library piece"));
                }
                check_elements(&item["elements"])?;
            }
            let record = json!({"v":1,"items":items});
            if serde_json::to_vec(&record)?.len() > LIMIT {
                return Err(invalid("Library is too large"));
            }
            store.write_json(library, &record)?;
        }
        "image-add" => {
            load(store, id)?;
            let bytes = p["bytes"].as_str().ok_or_else(|| invalid("Invalid image"))?;
            let bytes = STANDARD.decode(bytes).map_err(|_| invalid("Invalid image"))?;
            reply["reference"] = json!(notes::store_image(store, &bytes)?);
        }
        "export" => {
            load(store, id)?;
            let data = p["data"].as_str().ok_or_else(|| invalid("Invalid export data"))?;
            let bytes = match p["format"].as_str() {
                Some("png") => png_with_limit(data, EXPORT_PNG_BYTES)?,
                Some("svg") if data.starts_with("<svg ") && data.ends_with("</svg>") => data.as_bytes().to_vec(),
                Some("mermaid") => data.as_bytes().to_vec(),
                Some("excalidraw") if serde_json::from_str::<Value>(data).is_ok_and(|d| d["type"] == "excalidraw") => {
                    data.as_bytes().to_vec()
                }
                _ => return Err(invalid("Invalid drawing format")),
            };
            let destination = p["destination"]
                .as_str()
                .ok_or_else(|| invalid("Invalid destination"))?;
            let destination = std::path::Path::new(destination);
            let dir = destination
                .parent()
                .filter(|p| p.is_absolute())
                .ok_or_else(|| invalid("Invalid destination"))?;
            let file = destination
                .file_name()
                .and_then(|s| s.to_str())
                .ok_or_else(|| invalid("Invalid destination"))?;
            Store::new(dir).write_bytes_no_backup(file, &bytes)?;
        }
        _ => return Err(invalid("Unknown drawing request")),
    }
    Ok(reply)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn drawing_round_trip_and_exports() -> io::Result<()> {
        let dir = std::env::temp_dir().join(format!("epoch-drawing-test-{}-{}", std::process::id(), now()));
        let store = Store::new(&dir);
        let id = json!(MAIN);
        let drawing = create(&store, &id)?;
        let scene =
            json!({"v":2,"paper":"white","elements":[{"id":"aaaaaaaa","type":"rect","x":0,"y":0,"w":12,"h":12}]});
        let saved = call(
            &store,
            "save",
            &json!({"id":id,"scene":scene,"expected":drawing["updatedAt"]}),
        )?;
        assert_eq!(list(&store)?.len(), 1);
        assert_eq!(load(&store, &id)?["scene"], scene);
        assert_eq!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":scene,"expected":drawing["updatedAt"]})
            )?["error"],
            "conflict"
        );
        assert!(path(&json!("../other")).is_err());
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"expected":saved["updatedAt"],"scene":{"v":2,"elements":vec![Value::Null;5001]}})
            )
            .is_err()
        );

        let library = json!([{"name":"Rect","elements":scene["elements"]}]);
        call(&store, "library-save", &json!({"list":library}))?;
        assert_eq!(call(&store, "library", &Value::Null)?["library"], library);
        let svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>";
        let destination = dir.join("drawing.svg");
        call(
            &store,
            "export",
            &json!({"id":id,"format":"svg","destination":destination,"data":svg}),
        )?;
        assert_eq!(std::fs::read_to_string(destination)?, svg);
        let png_url = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4n2DwHwAGgAKP2S4NdgAAAABJRU5ErkJggg==";
        assert!(png_with_limit(png_url, 12).is_err());
        assert!(png_with_limit(png_url, EXPORT_PNG_BYTES).is_ok());
        let destination = dir.join("drawing.png");
        call(
            &store,
            "export",
            &json!({"id":id,"format":"png","destination":destination,"data":png_url}),
        )?;
        assert!(std::fs::read(destination)?.starts_with(b"\x89PNG\r\n\x1a\n"));

        let embedded = call(&store, "create", &Value::Null)?["id"].clone();
        let note = notes::call(
            &store,
            "create",
            &json!({"title":"Note","markdown":format!("![](epoch-draw:{})", embedded.as_str().unwrap())}),
        )?["doc"]
            .clone();
        let legacy_embedded = call(&store, "create", &Value::Null)?["id"].clone();
        let legacy_note = notes::call(
            &store,
            "create",
            &json!({"title":"Legacy note","markdown":format!("![](dot-draw:{})", legacy_embedded.as_str().unwrap())}),
        )?["doc"]
            .clone();
        let second_note = notes::call(
            &store,
            "create",
            &json!({"title":"Second note","markdown":note["markdown"]}),
        )?["doc"]
            .clone();
        notes::call(
            &store,
            "update",
            &json!({
                "id":second_note["id"], "expected":second_note["updatedAt"], "markdown":"Unlinked"
            }),
        )?;
        assert!(load(&store, &embedded).is_ok());
        let file = store.resolve(&path(&embedded)?)?;
        let original = std::fs::read(&file)?;
        std::fs::remove_file(&file)?;
        std::fs::create_dir(&file)?;
        assert!(
            notes::call(
                &store,
                "update",
                &json!({"id":note["id"],"expected":note["updatedAt"],"markdown":"Removed drawing"}),
            )
            .is_err()
        );
        assert!(store.resolve("docs/pending-notes.json")?.try_exists()?);
        std::fs::remove_dir(&file)?;
        std::fs::write(&file, original)?;
        notes::call(&store, "workspace", &Value::Null)?;
        assert!(load(&store, &embedded).is_err());
        assert!(!store.resolve("docs/pending-notes.json")?.try_exists()?);

        let reference = notes::store_image(&store, &png(png_url)?)?;
        assert!(reference.starts_with("epoch-asset:"));
        let mut scene = scene;
        scene["elements"][0]["type"] = json!("image");
        scene["elements"][0]["ref"] = json!(reference);
        call(
            &store,
            "save",
            &json!({"id":id,"scene":scene,"expected":saved["updatedAt"]}),
        )?;
        assert!(valid_card(
            &json!({"kind":"link","title":"Site","url":"https://example.com","shot":reference.replacen("epoch-asset:", "dot-asset:", 1)})
        ));
        assert!(
            notes::call(
                &store,
                "image-read",
                &json!({"reference":reference.replacen("epoch-asset:", "dot-asset:", 1)})
            )?["url"]
                .is_string()
        );
        assert!(load(&store, &legacy_embedded).is_ok());
        assert_eq!(legacy_note["title"], "Legacy note");
        let shared = notes::call(
            &store,
            "create",
            &json!({"title":"Image","markdown":format!("![]({reference})")}),
        )?["doc"]
            .clone();
        notes::call(
            &store,
            "delete",
            &json!({"id":shared["id"],"expected":shared["updatedAt"]}),
        )?;
        notes::call(&store, "hard-delete", &json!({"id":shared["id"],"confirmed":true}))?;
        assert!(notes::call(&store, "image-read", &json!({"reference":reference}))?["url"].is_string());
        let mut drawing = load(&store, &id)?;
        let name = notes::new_asset_name(&store, "png")?;
        drawing["preview"] = json!(format!("epoch-asset:{name}"));
        let pending = json!({"drawing":drawing,"image":png_url});
        store.write_json(PENDING, &pending)?;
        let asset_path = store.resolve(&format!("docs/assets/{name}"))?;
        std::fs::create_dir(&asset_path)?;
        // Emulate an interruption after the journal is durable and before the image can be installed.
        assert!(finish_save(&store, &pending).is_err());
        assert!(store.resolve(PENDING)?.try_exists()?);
        std::fs::remove_dir(&asset_path)?;
        assert_eq!(
            call(&store, "get", &json!({"id":id}))?["drawing"]["preview"],
            drawing["preview"]
        );
        assert!(asset_path.is_file());
        assert!(!store.resolve(PENDING)?.try_exists()?);
        let file = store.resolve(&path(&id)?)?;
        std::fs::write(&file, b"broken")?;
        assert_eq!(load(&store, &id)?["id"], id);
        assert!(store.resolve(&format!("{}.bad", path(&id)?))?.is_file());
        assert!(!valid_card(
            &json!({"kind":"link","title":"Site","url":"https://example.com","shot":"../image"})
        ));
        std::fs::remove_dir_all(dir)
    }

    #[test]
    fn rich_text_preferences_links_sources_and_ai_summary() -> io::Result<()> {
        let dir = std::env::temp_dir().join(format!("epoch-drawing-rich-{}-{}", std::process::id(), now()));
        let store = Store::new(&dir);
        let id = json!(MAIN);
        let drawing = create(&store, &id)?;
        let rich = json!([
            {"style":"heading","runs":[{"text":"Title","b":true,"colour":"accent"}]},
            {"list":"check","indent":1,"done":true,"runs":[{"text":"Done item","link":"https://example.com/spec"}]},
            {"list":"bullet","runs":[{"text":"Sub ","i":true,"hl":"yellow"},{"text":"board","font":"dots"}]}
        ]);
        let scene = json!({
            "v": 2,
            "paper": "white",
            "elements": [
                {
                    "id": "aaaaaaaa",
                    "type": "rect",
                    "x": 10, "y": 20, "w": 160, "h": 80,
                    "font": "round",
                    "lh": 1.5,
                    "link": format!("epoch://draw/{MAIN}"),
                    "text": "Title\nDone item\nSub board",
                    "size": 16,
                    "rich": rich
                },
                {
                    "id": "bbbbbbbb",
                    "type": "ellipse",
                    "x": 240, "y": 20, "w": 120, "h": 80,
                    "font": "dots",
                    "text": "Target",
                    "size": 14
                },
                {
                    "id": "cccccccc",
                    "type": "arrow",
                    "x": 170, "y": 60, "w": 70, "h": 0,
                    "points": [0, 0, 70, 0],
                    "a": "aaaaaaaa",
                    "b": "bbbbbbbb",
                    "text": "connects",
                    "size": 12
                }
            ]
        });
        let saved = call(
            &store,
            "save",
            &json!({"id":id,"scene":scene,"expected":drawing["updatedAt"]}),
        )?;
        let loaded = call(&store, "get", &json!({"id":id}))?;
        assert_eq!(loaded["drawing"]["scene"]["elements"][0]["rich"], rich);
        assert_eq!(loaded["drawing"]["scene"]["elements"][0]["lh"], 1.5);
        assert_eq!(loaded["drawing"]["scene"]["elements"][1]["font"], "dots");

        let mut bad_rich = scene.clone();
        bad_rich["elements"][0]["rich"][0]["runs"][0]["link"] = json!("javascript:alert(1)");
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":bad_rich,"expected":saved["updatedAt"]})
            )
            .is_err()
        );

        let mut bad_font = scene.clone();
        bad_font["elements"][0]["font"] = json!("comic");
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":bad_font,"expected":saved["updatedAt"]})
            )
            .is_err()
        );

        let mut bad_lh = scene.clone();
        bad_lh["elements"][0]["lh"] = json!(1.7);
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":bad_lh,"expected":saved["updatedAt"]})
            )
            .is_err()
        );

        let mut bad_link = scene.clone();
        bad_link["elements"][0]["link"] = json!("https://user:pass@example.com");
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":bad_link,"expected":saved["updatedAt"]})
            )
            .is_err()
        );

        let mut bad_keys = scene.clone();
        bad_keys["elements"][0]["rich"][0]["extra"] = json!(true);
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":bad_keys,"expected":saved["updatedAt"]})
            )
            .is_err()
        );

        let prefs = call(
            &store,
            "preferences",
            &json!({
                "libraryOpen": true,
                "libraryFolded": true,
                "librarySections": {"Yours": true, "Stickers": false},
                "toolLock": true,
                "minimap": false,
                "recentShapes": ["triangle", "hexagon"]
            }),
        )?;
        assert_eq!(prefs["preferences"]["libraryOpen"], true);
        assert_eq!(prefs["preferences"]["librarySections"]["Stickers"], false);
        assert_eq!(
            call(&store, "get", &json!({"id":id}))?["preferences"],
            prefs["preferences"]
        );
        assert!(call(&store, "preferences", &json!({"libraryOpen": "yes"})).is_err());

        let embedded = call(&store, "create", &Value::Null)?["id"].clone();
        notes::call(
            &store,
            "create",
            &json!({"title":"Drawing note","kind":"drawing","markdown":format!("![](epoch-draw:{})", embedded.as_str().unwrap())}),
        )?;
        let regular = notes::call(&store, "create", &json!({"title":"Regular note","markdown":"Body"}))?["doc"].clone();
        let sources = call(&store, "card-sources", &Value::Null)?;
        let note_rows = sources["notes"].as_array().unwrap();
        assert_eq!(note_rows.len(), 1);
        assert_eq!(note_rows[0]["ref"], regular["id"]);

        let summary = summary_for_chat(
            &store,
            &json!({"id":id,"action":"critique","ids":["aaaaaaaa","cccccccc"]}),
        )?;
        assert!(summary.text.contains("Drawing: Canvas (selection, 2 elements)"));
        assert!(summary.text.contains("[x] [Done item](https://example.com/spec)"));
        assert!(summary.text.contains("from \"Title\" -> \"Target\""));
        assert!(summary.partial);
        assert!(summary.draft.contains("Review the selection"));
        assert!(summary_for_chat(&store, &json!({"id":id,"action":"unknown"})).is_err());
        assert!(summary_for_chat(&store, &json!({"id":id,"action":"clean","ids":["missing1"]})).is_err());

        #[cfg(unix)]
        {
            let target = dir.join("real.svg");
            let link = dir.join("symlink.svg");
            std::fs::write(&target, b"keep")?;
            std::os::unix::fs::symlink(&target, &link)?;
            assert!(call(&store, "export", &json!({"id":id,"format":"svg","destination":link,"data":"<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>"})).is_err());
            assert_eq!(std::fs::read(&target)?, b"keep");
        }

        std::fs::remove_dir_all(dir)
    }

    #[test]
    fn list_skips_unreadable_drawings_and_returns_valid_ones() -> io::Result<()> {
        let dir = std::env::temp_dir().join(format!("epoch-draw-skip-{}", uuid::Uuid::new_v4().simple()));
        let store = Store::new(dir.clone());
        let good_id = json!("0123456789abcdef");
        create(&store, &good_id)?;
        let bad_file = store.resolve("docs/drawings/fedcba9876543210.json")?;
        std::fs::create_dir_all(bad_file.parent().unwrap())?;
        std::fs::write(&bad_file, b"{not valid json")?;
        let rows = list(&store)?;
        assert_eq!(rows.len(), 1);
        assert_eq!(rows[0]["id"], good_id);
        std::fs::remove_dir_all(dir)
    }
}
