/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Input comes from a native open panel. No caller in a page can supply
//! the filesystem path. Only the reviewed excerpt leaves this document.

use super::{Chat, Context, ImageAttachment, MAX_CONTEXT, Value, bad, field, id, invalid, json, now};
use crate::notes_image;
use crate::storage::read_file;
use base64::{Engine as _, engine::general_purpose::STANDARD};
use std::io;
use std::path::Path;
use zeroize::Zeroizing;

const MAX_FILE: usize = 512 * 1024;
pub(super) const MAX_IMAGE: usize = 5 * 1024 * 1024;
const MAX_PDF_FILE: u64 = 25 * 1024 * 1024;

pub(super) fn image_mime(ext: &str) -> Option<&'static str> {
    match ext {
        "png" => Some("image/png"),
        "jpg" | "jpeg" => Some("image/jpeg"),
        "gif" => Some("image/gif"),
        "webp" => Some("image/webp"),
        _ => None,
    }
}

fn forbidden_char(c: char) -> bool {
    matches!(
        c,
        '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}'..='\u{200f}' | '\u{feff}'
    )
}

impl Chat {
    pub(super) fn attach_file(&mut self, p: &Value) -> io::Result<Value> {
        let owner = p["owner"].as_u64().filter(|n| *n > 0).ok_or_else(bad)?;
        let path = Path::new(field(p, "path")?);
        let invalid_type = || invalid("Choose a text, PDF or image file");
        let Ok(meta) = path.symlink_metadata() else {
            return Err(invalid_type());
        };
        if !path.is_absolute() || !meta.is_file() {
            return Err(invalid_type());
        }
        let name = path.file_name().and_then(|s| s.to_str()).ok_or_else(invalid_type)?;
        if name.chars().any(|c| c.is_control() || forbidden_char(c)) || name.len() > 255 {
            return Err(invalid_type());
        }
        let ext = path
            .extension()
            .and_then(|v| v.to_str())
            .map(|e| e.to_ascii_lowercase())
            .ok_or_else(invalid_type)?;

        match ext.as_str() {
            "txt" | "md" | "markdown" | "csv" | "tsv" | "json" | "log" | "rst" => {
                let invalid_text = || invalid("Choose a UTF-8 text file up to 512 KB");
                let bytes = Zeroizing::new(
                    read_file(path, MAX_FILE)
                        .map_err(|_| invalid_text())?
                        .ok_or_else(invalid_text)?,
                );
                let raw = std::str::from_utf8(&bytes).map_err(|_| invalid_text())?;
                let source = raw.strip_prefix('\u{feff}').unwrap_or(raw);
                if source.trim().is_empty()
                    || source
                        .chars()
                        .any(|c| forbidden_char(c) || c.is_control() && !matches!(c, '\n' | '\t' | '\r'))
                {
                    return Err(invalid_text());
                }
                // Normalize line endings for both the preview and provider. Never send
                // text the preview doesn't include, even if a UTF-8 character straddles the limit.
                let end = source.floor_char_boundary(MAX_CONTEXT);
                let text = source[..end].replace("\r\n", "\n").replace('\r', "\n");
                if text.trim().is_empty() {
                    return Err(invalid("No readable text in this excerpt"));
                }
                let context = Context {
                    id: id(),
                    host: "Local text file".into(),
                    text,
                    kind: "file",
                    partial: end < source.len(),
                    account: false,
                    filename: Some(name.into()),
                    image: None,
                    shown_pages: None,
                    total_pages: None,
                    owner: Some(owner),
                    draft: None,
                    created: now(),
                    approved: None,
                };
                Ok(self.attach_local(context, owner))
            }
            "png" | "jpg" | "jpeg" | "gif" | "webp" => {
                let invalid_image = || invalid("Choose an image up to 5 MB");
                let bytes = Zeroizing::new(
                    read_file(path, MAX_IMAGE)
                        .map_err(|_| invalid_image())?
                        .ok_or_else(invalid_image)?,
                );
                let (clean_ext, clean) =
                    notes_image::strip_with_limit(&bytes, MAX_IMAGE).map_err(|_| invalid_image())?;
                let clean = Zeroizing::new(clean);
                if clean.len() > MAX_IMAGE {
                    return Err(invalid_image());
                }
                let mime = image_mime(clean_ext).ok_or_else(invalid_image)?;
                let data = STANDARD.encode(&*clean);
                let context = Context {
                    id: id(),
                    host: "Local picture".into(),
                    text: String::new(),
                    kind: "picture",
                    partial: false,
                    account: false,
                    filename: Some(name.into()),
                    image: Some(ImageAttachment { mime, data }),
                    shown_pages: None,
                    total_pages: None,
                    owner: Some(owner),
                    draft: None,
                    created: now(),
                    approved: None,
                };
                Ok(self.attach_local(context, owner))
            }
            "pdf" => {
                if meta.len() == 0 || meta.len() > MAX_PDF_FILE {
                    return Err(invalid("Choose a PDF up to 25 MB"));
                }
                let raw = p["pdfText"]
                    .as_str()
                    .ok_or_else(|| invalid("No readable text in this PDF"))?;
                let cleaned: String = raw
                    .replace("\r\n", "\n")
                    .replace(['\r', '\u{000c}'], "\n")
                    .chars()
                    .filter(|&c| !forbidden_char(c) && (!c.is_control() || matches!(c, '\n' | '\t')))
                    .collect();
                let end = cleaned.floor_char_boundary(MAX_CONTEXT);
                let text = cleaned[..end].trim().to_owned();
                if text.is_empty() {
                    return Err(invalid("No readable text in this PDF"));
                }
                let shown_pages = p["pdfShownPages"]
                    .as_u64()
                    .and_then(|n| u32::try_from(n).ok())
                    .filter(|n| *n > 0);
                let total_pages = p["pdfTotalPages"]
                    .as_u64()
                    .and_then(|n| u32::try_from(n).ok())
                    .filter(|n| *n > 0);
                let partial = p["pdfTruncated"].as_bool().unwrap_or(false)
                    || end < cleaned.len()
                    || matches!((shown_pages, total_pages), (Some(s), Some(t)) if s < t);
                let context = Context {
                    id: id(),
                    host: "Local PDF".into(),
                    text,
                    kind: "file",
                    partial,
                    account: false,
                    filename: Some(name.into()),
                    image: None,
                    shown_pages,
                    total_pages,
                    owner: Some(owner),
                    draft: None,
                    created: now(),
                    approved: None,
                };
                Ok(self.attach_local(context, owner))
            }
            _ => Err(invalid_type()),
        }
    }

    pub(super) fn attach_local(&mut self, context: Context, owner: u64) -> Value {
        let response = json!({"ok":true,"context":context});
        self.contexts.retain(|c| c.owner != Some(owner));
        self.contexts.push_front(context);
        self.contexts.truncate(8);
        response
    }
}
