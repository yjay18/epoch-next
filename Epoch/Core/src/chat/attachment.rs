/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

//! Input comes from a native open panel. No caller in a page can supply
//! the filesystem path. Only the reviewed excerpt leaves this document.

use super::{Chat, Context, MAX_CONTEXT, Value, bad, field, id, invalid, json, now};
use crate::storage::read_file;
use std::io;
use std::path::Path;
use zeroize::Zeroizing;

const MAX_FILE: usize = 512 * 1024;

impl Chat {
    pub(super) fn attach_text(&mut self, p: &Value) -> io::Result<Value> {
        let owner = p["owner"].as_u64().filter(|n| *n > 0).ok_or_else(bad)?;
        let path = Path::new(field(p, "path")?);
        let invalid_file = || invalid("Choose a UTF-8 text file up to 512 KB");
        if !path.is_absolute()
            || !path.symlink_metadata().is_ok_and(|m| m.is_file())
            || !path.extension().and_then(|v| v.to_str()).is_some_and(|ext| {
                matches!(
                    ext.to_ascii_lowercase().as_str(),
                    "txt" | "md" | "markdown" | "csv" | "tsv" | "json" | "log" | "rst"
                )
            })
        {
            return Err(invalid_file());
        }
        let name = path.file_name().and_then(|s| s.to_str()).ok_or_else(invalid_file)?;
        let forbidden = |c: char| matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}'..='\u{200f}' | '\u{feff}');
        if name.chars().any(|c| c.is_control() || forbidden(c)) || name.len() > 255 {
            return Err(invalid_file());
        }
        let bytes = Zeroizing::new(
            read_file(path, MAX_FILE)
                .map_err(|_| invalid_file())?
                .ok_or_else(invalid_file)?,
        );
        let raw = std::str::from_utf8(&bytes).map_err(|_| invalid_file())?;
        let source = raw.strip_prefix('\u{feff}').unwrap_or(raw);
        if source.trim().is_empty()
            || source
                .chars()
                .any(|c| forbidden(c) || c.is_control() && !matches!(c, '\n' | '\t' | '\r'))
        {
            return Err(invalid_file());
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
            filename: Some(name.into()),
            owner: Some(owner),
            draft: None,
            created: now(),
            approved: None,
        };
        Ok(self.attach_local(context, owner))
    }

    pub(super) fn attach_local(&mut self, context: Context, owner: u64) -> Value {
        let response = json!({"ok":true,"context":context});
        self.contexts.retain(|c| c.owner != Some(owner));
        self.contexts.push_front(context);
        self.contexts.truncate(8);
        response
    }
}
