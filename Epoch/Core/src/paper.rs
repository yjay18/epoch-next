/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local print plans. Web pages supply rendered text from the active document,
//! never markup for a second renderer. A native file picker chooses the only
//! writable destination. The PDF itself crosses the ABI as a borrowed slice.

mod layout;
mod note;
pub(crate) use layout::cuts;
#[cfg(test)]
mod tests;

use crate::{drawings, page_context, reading, storage::Store};
use base64::{Engine as _, engine::general_purpose::STANDARD};
use serde_json::{Value, json};
use std::io;
use std::path::Path;
use std::sync::Mutex;

pub(crate) const MAX_PDF: usize = 64 * 1024 * 1024;

fn bad() -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, "Could not prepare this document")
}

fn label(value: &Value, fallback: &str) -> String {
    let title: String = value
        .as_str()
        .unwrap_or_default()
        .chars()
        .filter(|c| !c.is_control() && !matches!(*c,'\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        .take(240)
        .collect();
    if title.trim().is_empty() {
        fallback.to_owned()
    } else {
        title.trim().to_owned()
    }
}

fn filename(title: &str) -> String {
    let stem: String = title
        .chars()
        .map(|c| if "<>:\"/\\|?*".contains(c) { '_' } else { c })
        .scan(0, |length, c| {
            *length += c.len_utf8();
            (*length <= 168).then_some(c)
        })
        .collect();
    let stem = stem.trim_matches([' ', '.']);
    format!("{}.pdf", if stem.is_empty() { "Document" } else { stem })
}

fn article(mut item: Value) -> Value {
    // Omit addresses, saved IDs and quotes which are not anchored to the article.
    let mut blocks = item["blocks"].take();
    if let Some(marks) = item["marks"].as_array() {
        for mark in marks {
            let Some(i) = mark["block"].as_u64().and_then(|v| usize::try_from(v).ok()) else {
                continue;
            };
            let Some(quote) = mark["quote"].as_str() else { continue };
            let Some(start) = mark["start"].as_u64().and_then(|v| usize::try_from(v).ok()) else {
                continue;
            };
            let Some(text) = blocks[i]["text"].as_str() else {
                continue;
            };
            let count = quote.encode_utf16().count();
            if count > 0 && text.encode_utf16().skip(start).take(count).eq(quote.encode_utf16()) {
                let block = &mut blocks[i];
                if !block["marks"].is_array() {
                    block["marks"] = json!([]);
                }
                if let Some(ranges) = block["marks"].as_array_mut() {
                    ranges.push(json!([start, count]));
                }
            }
        }
    }
    // Insert the marker after matching the original text so stored offsets
    // remain valid. The shaping APIs use UTF-16 indices, as does Reader.
    for block in blocks.as_array_mut().into_iter().flatten() {
        if block["kind"] != "list" {
            continue;
        }
        let Some(text) = block["text"].as_str().filter(|s| !s.starts_with('•')) else {
            continue;
        };
        const PREFIX: &str = "•  ";
        block["text"] = json!(format!("{PREFIX}{text}"));
        for mark in block["marks"].as_array_mut().into_iter().flatten() {
            if let Some(start) = mark[0].as_u64() {
                mark[0] = json!(start + PREFIX.encode_utf16().count() as u64);
            }
        }
    }
    json!({"title":label(&item["title"],"Article"),"source":label(&item["host"],"Reader"),
        "blocks":blocks,"partial":item["partial"] == true})
}

fn page(p: &Value) -> io::Result<Value> {
    let url = page_context::restorable(p["url"].as_str().ok_or_else(bad)?).ok_or_else(bad)?;
    let host = url.host_str().ok_or_else(bad)?;
    let mut doc = if p["capture"].as_str().is_some_and(|s| !s.is_empty()) {
        let report: Value = serde_json::from_str(p["capture"].as_str().ok_or_else(bad)?).map_err(|_| bad())?;
        if report["url"] != p["url"] {
            return Err(bad());
        }
        if report["sensitive"] == true {
            return Err(io::Error::other("A sensitive form is open on this page"));
        }
        if report["blocks"].as_array().is_some_and(Vec::is_empty) {
            json!({"title":label(&p["title"],host),"source":host,"blocks":[]})
        } else {
            let captured = reading::Article::from_extracted(
                p["url"].as_str().ok_or_else(bad)?,
                p["title"].as_str().unwrap_or_default(),
                report,
            )?;
            article(serde_json::to_value(captured)?)
        }
    } else {
        json!({"title":label(&p["title"],host),"source":host,"blocks":[]})
    };
    doc["web"] = Value::Bool(true);
    Ok(doc)
}

pub(crate) fn prepare(
    store: Option<&Store>,
    library: &Mutex<reading::Library>,
    method: &str,
    data: &str,
) -> io::Result<Value> {
    let limit = if method == "drawing" {
        drawings::EXPORT_PNG_BYTES.div_ceil(3) * 4 + 8192
    } else {
        6 * 1024 * 1024 + 8192
    };
    if data.len() > limit {
        return Err(bad());
    }
    let p: Value = serde_json::from_str(data).map_err(|_| bad())?;
    if method == "layout" {
        return layout::plan(&p);
    }
    if p["private"] != false {
        return Err(bad());
    }
    let mut doc = match method {
        "page" => page(&p)?,
        "reading" => {
            let saved = library
                .lock()
                .unwrap_or_else(|e| e.into_inner())
                .call(store.ok_or_else(bad)?, "get", &p)?;
            article(saved["item"].clone())
        }
        "note" => note::document(store.ok_or_else(bad)?, &p)?,
        "drawing" => {
            let store = store.ok_or_else(bad)?;
            drawings::load(store, &p["id"])?;
            let bytes = drawings::png_with_limit(p["data"].as_str().ok_or_else(bad)?, drawings::EXPORT_PNG_BYTES)?;
            let title = drawings::title(store, &p["id"])?;
            json!({"title":label(&json!(title),"Drawing"),"source":"Epoch Next Draw","drawing":STANDARD.encode(bytes)})
        }
        _ => return Err(bad()),
    };
    doc["filename"] = json!(filename(doc["title"].as_str().ok_or_else(bad)?));
    doc["ok"] = Value::Bool(true);
    Ok(doc)
}

pub(crate) fn save(destination: &str, bytes: &[u8]) -> io::Result<()> {
    let path = Path::new(destination);
    let name = path.file_name().and_then(|f| f.to_str()).ok_or_else(bad)?;
    if !path.is_absolute()
        || !path.extension().is_some_and(|ext| ext.eq_ignore_ascii_case("pdf"))
        || !bytes.starts_with(b"%PDF-")
        || bytes.len() > MAX_PDF
        || !bytes.trim_ascii_end().ends_with(b"%%EOF")
    {
        return Err(bad());
    }
    let parent = path.parent().filter(|dir| dir.is_dir()).ok_or_else(bad)?;
    Store::new(parent).write_bytes_no_backup(name, bytes)
}
