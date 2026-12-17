/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{STANDARD, Store, Value, bad, io, json, label};
use crate::{drawings, notes, notes_image, storage};
use base64::Engine as _;

// Only resolve Epoch Next's own opaque local image references. Web/file links,
// HTML and style declarations in the document never become Qt resources.
fn image(store: &Store, line: &str, budget: &mut usize) -> Option<Value> {
    let (alt, reference) = line.strip_prefix("![")?.split_once("](")?;
    let reference = reference.strip_suffix(')')?;
    let asset = if let Some(id) = notes::strip_draw_prefix(reference) {
        let drawing = drawings::load(store, &json!(id)).ok()?;
        notes::strip_asset_prefix(drawing["preview"].as_str()?)?.to_owned()
    } else {
        notes::strip_asset_prefix(reference)?.to_owned()
    };
    if !notes::valid_asset(&asset) {
        return None;
    }
    let bytes = storage::read_bytes(
        store,
        &format!("docs/assets/{asset}"),
        (*budget).min(notes_image::MAX_BYTES),
    )
    .ok()??;
    let (kind, bytes) = notes_image::strip(&bytes).ok()?;
    *budget = budget.checked_sub(bytes.len())?;
    Some(json!({"kind":"image","type":kind,"data":STANDARD.encode(bytes),"text":alt}))
}

fn text(kind: &str, value: &str) -> Value {
    // Inline emphasis ranges are in UTF-16 for QTextLayout. Unclosed markers
    // and all other syntax stay literal so exports do not lose their content.
    let mut body = String::new();
    let mut runs = Vec::new();
    let mut rest = value;
    let mut offset = 0;
    while !rest.is_empty() && runs.len() < 256 {
        let symbol = ["**", "~~", "\x60"].into_iter().find(|s| rest.starts_with(s));
        if let Some(delimiter) = symbol {
            let tail = &rest[delimiter.len()..];
            if let Some((inner, next)) = tail.split_once(delimiter)
                && !inner.is_empty()
            {
                let length = inner.encode_utf16().count();
                runs.push(json!([offset, length, delimiter]));
                body.push_str(inner);
                offset += length;
                rest = next;
                continue;
            }
        }
        let Some(ch) = rest.chars().next() else {
            break;
        };
        body.push(ch);
        rest = &rest[ch.len_utf8()..];
        offset += ch.len_utf16();
    }
    body.push_str(rest);
    json!({"kind":kind,"text":body,"runs":runs})
}

fn line_kind(line: &str) -> (&str, String) {
    for (prefix, bullet) in [
        ("- [x] ", "☑ "),
        ("- [X] ", "☑ "),
        ("- [ ] ", "☐ "),
        ("- ", "• "),
        ("* ", "• "),
    ] {
        if let Some(text) = line.strip_prefix(prefix) {
            return ("list", format!("{bullet}{text}"));
        }
    }
    if let Some((marks, title)) = line.split_once(' ')
        && (1..=6).contains(&marks.len())
        && marks.bytes().all(|c| c == b'#')
    {
        return ("heading", title.to_owned());
    }
    if let Some(quote) = line.strip_prefix("> ") {
        return ("quote", quote.to_owned());
    }
    ("text", line.to_owned())
}

pub(super) fn document(store: &Store, p: &Value) -> io::Result<Value> {
    let saved = notes::call(store, "get", &json!({"id":p["id"]}))?;
    if saved["ok"] != true {
        return Err(bad());
    }
    let current = &saved["doc"];
    let title = label(p.get("title").unwrap_or(&current["title"]), "Untitled");
    let markdown = p
        .get("markdown")
        .unwrap_or(&current["markdown"])
        .as_str()
        .filter(|s| !s.contains('\0') && s.len() <= 1024 * 1024)
        .ok_or_else(bad)?;
    let mut budget = 12 * 1024 * 1024;
    let mut code = false;
    let mut blocks = Vec::new();
    let mut omitted = 0;
    for raw in markdown.lines() {
        let line = raw.trim();
        if line.starts_with("\x60\x60\x60") {
            code = !code;
            continue;
        }
        if !code && line.is_empty() {
            continue;
        }
        if blocks.len() >= 8192 || line.len() > 256 * 1024 {
            return Err(io::Error::other(
                "This note is too long to print. Export Markdown instead.",
            ));
        }
        if code {
            blocks.push(json!({"kind":"code","text":raw}));
        } else if line.starts_with("![") && line.contains("](") && line.ends_with(')') {
            if let Some(block) = image(store, line, &mut budget) {
                blocks.push(block);
            } else {
                omitted += 1;
                let caption = line
                    .get(2..)
                    .and_then(|s| s.split_once("]("))
                    .map(|pair| pair.0)
                    .filter(|s| !s.is_empty())
                    .unwrap_or("Image omitted");
                blocks.push(text("quote", caption));
            }
        } else {
            let (kind, value) = line_kind(line);
            blocks.push(text(kind, &value));
        }
    }
    Ok(json!({"title":title,"source":"Epoch Next Notes","blocks":blocks,"omitted":omitted}))
}
