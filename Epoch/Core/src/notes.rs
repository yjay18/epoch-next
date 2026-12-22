/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{notes_image, storage::Store};
use base64::{Engine, engine::general_purpose::STANDARD};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use std::time::{SystemTime, UNIX_EPOCH};

fn now_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

pub(crate) fn valid_title(s: &str) -> bool {
    name(&json!(s), 200).is_ok()
}

pub(crate) fn valid_markdown(s: &str) -> bool {
    !s.contains('\0') && s.len() <= 1024 * 1024
}

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, message)
}

fn name(value: &Value, limit: usize) -> io::Result<&str> {
    let name = value.as_str().unwrap_or_default().trim();
    if name.is_empty()
        || matches!(name, "." | "..")
        || name.contains(['/', '\\', '\0'])
        || name.chars().any(char::is_control)
        || name.encode_utf16().count() > limit
    {
        return Err(invalid("Invalid name"));
    }
    Ok(name)
}

pub(crate) fn valid_id(id: &str) -> bool {
    id.len() == 16 && id.bytes().all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
}

fn path(id: &Value) -> io::Result<String> {
    let id = id
        .as_str()
        .filter(|id| valid_id(id))
        .ok_or_else(|| invalid("Invalid note ID"))?;
    Ok(format!("docs/{id}.json"))
}

fn records(store: &Store, deleted: bool) -> io::Result<Vec<Value>> {
    let entries = match std::fs::read_dir(store.resolve("docs")?) {
        Ok(entries) => entries,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(error) => return Err(error),
    };
    let mut docs = Vec::new();
    for entry in entries {
        let entry = entry?;
        let file = entry.file_name();
        let Some(id) = file
            .to_str()
            .and_then(|file| file.strip_suffix(".json"))
            .filter(|id| valid_id(id))
        else {
            continue;
        };
        if let Some(doc) = store.read_json(&path(&json!(id))?)?
            && doc["id"] == id
            && doc["deletedAt"].is_null() != deleted
        {
            docs.push(doc);
        }
    }
    docs.sort_by_key(|doc| std::cmp::Reverse(doc["updatedAt"].as_u64().unwrap_or_default()));
    Ok(docs)
}

fn list(store: &Store) -> io::Result<Vec<Value>> {
    records(store, false)
}

fn tokens(markdown: &str) -> Vec<(bool, String, std::ops::Range<usize>)> {
    let mut tokens = Vec::new();
    let mut chunk = 0;
    let mut offset = 0;
    let mut lists = Vec::new();
    let mut fence: Option<(u8, usize, usize)> = None;
    for line in markdown.split_inclusive('\n') {
        let mut body = line;
        loop {
            let trimmed = body.trim_start_matches(' ');
            if body.len() - trimmed.len() > 3 || !trimmed.starts_with('>') {
                break;
            }
            body = trimmed[1..].strip_prefix(' ').unwrap_or(&trimmed[1..]);
        }
        let spaces = body.len() - body.trim_start_matches(' ').len();
        if !body.trim().is_empty() {
            if fence.is_some_and(|(_, _, indent)| spaces < indent) {
                fence = None;
            }
            if fence.is_none() {
                while lists.last().is_some_and(|indent| *indent > spaces) {
                    lists.pop();
                }
            }
        }
        let mut indent = fence.map_or_else(|| lists.last().copied().unwrap_or(0), |f| f.2);
        body = body.get(indent..).unwrap_or("");
        if fence.is_none() {
            loop {
                let t = body.trim_start_matches(' ');
                if body.len() - t.len() > 3 {
                    break;
                }
                let digits = t.bytes().take_while(u8::is_ascii_digit).count();
                let rest = if t.starts_with(['-', '+', '*']) {
                    &t[1..]
                } else if (1..=9).contains(&digits) && t[digits..].starts_with(['.', ')']) {
                    &t[digits + 1..]
                } else {
                    break;
                };
                if !rest.starts_with([' ', '\t']) {
                    break;
                }
                let next = rest.trim_start_matches([' ', '\t']);
                indent += body.len() - next.len();
                lists.push(indent);
                body = next;
            }
        }
        let t = body.trim_start_matches(' ');
        let marker = t.bytes().next().unwrap_or(0);
        let width = t.bytes().take_while(|b| *b == marker).count();
        let boundary = body.len() - t.len() <= 3 && matches!(marker, b'`' | b'~') && width >= 3;
        let skip = if let Some((opened, count, _)) = fence {
            if boundary && opened == marker && width >= count && t[width..].trim().is_empty() {
                fence = None;
            }
            true
        } else if boundary {
            fence = Some((marker, width, indent));
            true
        } else {
            body.starts_with("    ")
                || body.starts_with('\t')
                || t.strip_prefix('[')
                    .and_then(|s| s.split_once(']'))
                    .is_some_and(|(label, rest)| !label.is_empty() && rest.starts_with(':'))
        };
        if skip {
            inline_tokens(&markdown[chunk..offset], chunk, &mut tokens);
            chunk = offset + line.len();
        }
        offset += line.len();
    }
    inline_tokens(&markdown[chunk..], chunk, &mut tokens);
    tokens
}

fn inline_tokens(line: &str, start: usize, tokens: &mut Vec<(bool, String, std::ops::Range<usize>)>) {
    let word = |c: char| c.is_alphanumeric() || matches!(c, '_' | '/' | '-');
    let mut pairs = std::collections::HashMap::new();
    let mut brackets = Vec::new();
    let mut ticks = std::collections::HashMap::new();
    let mut tick_ends = std::collections::HashMap::new();
    let mut chars = line.char_indices().peekable();
    while let Some((at, c)) = chars.next() {
        match c {
            '\\' => {
                chars.next();
            }
            '[' | '(' => brackets.push((at, c)),
            ']' | ')'
                if brackets
                    .last()
                    .is_some_and(|(_, open)| matches!((*open, c), ('[', ']') | ('(', ')'))) =>
            {
                let (open, _) = brackets.pop().unwrap();
                pairs.insert(open, at);
            }
            '`' => {
                let mut count = 1;
                while chars.next_if(|(_, c)| *c == '`').is_some() {
                    count += 1;
                }
                if let Some(previous) = ticks.insert(count, at) {
                    tick_ends.insert(previous, at + count);
                }
            }
            _ => {}
        }
    }
    let mut i = 0;
    while i < line.len() {
        let tail = &line[i..];
        let c = tail.chars().next().unwrap();
        let previous = line[..i].chars().next_back();
        if c == '\\' {
            i += 1 + tail[1..].chars().next().map_or(0, char::len_utf8);
            continue;
        }
        if c == '`' {
            i = tick_ends
                .get(&i)
                .copied()
                .unwrap_or_else(|| i + tail.bytes().take_while(|b| *b == b'`').count());
            continue;
        }
        if c == '<'
            && let Some(end) = tail.find('>')
        {
            i += end + 1;
            continue;
        }
        if c.is_ascii_alphabetic() && !previous.is_some_and(word) {
            let scheme = tail
                .bytes()
                .take_while(|b| b.is_ascii_alphanumeric() || matches!(*b, b'+' | b'.' | b'-'))
                .count();
            i += if tail[scheme..].starts_with(':')
                || tail.get(..4).is_some_and(|prefix| prefix.eq_ignore_ascii_case("www."))
            {
                tail.find(|c: char| c.is_whitespace() || c == '<' || c == '>')
                    .unwrap_or(tail.len())
            } else {
                scheme
            };
            continue;
        }
        if tail.starts_with("[[")
            && let (Some(&end), Some(&inner_end)) = (pairs.get(&i), pairs.get(&(i + 1)))
            && end == inner_end + 1
        {
            let mut title = String::new();
            let mut chars = line[i + 2..inner_end].trim().chars().peekable();
            while let Some(c) = chars.next() {
                if c == '\\'
                    && let Some(escaped) = chars.next_if(|c| matches!(c, '\\' | '[' | ']'))
                {
                    title.push(escaped);
                } else {
                    title.push(c);
                }
            }
            if !title.is_empty() && title.encode_utf16().count() <= 200 && !title.chars().any(|c| c < ' ') {
                tokens.push((true, title.to_lowercase(), start + i..start + end + 1));
            }
            i = end + 1;
            continue;
        }
        if c == '['
            && let Some(end) = pairs.get(&i).and_then(|end| pairs.get(&(end + 1)))
        {
            i = end + 1;
            continue;
        }
        if c == '#' && !previous.is_some_and(|c| word(c) || c == '#') {
            let length: usize = tail[1..].chars().take_while(|c| word(*c)).map(char::len_utf8).sum();
            if length != 0 {
                tokens.push((
                    false,
                    tail[1..1 + length].to_lowercase(),
                    start + i..start + i + length + 1,
                ));
                i += length + 1;
                continue;
            }
        }
        i += c.len_utf8();
    }
}

fn tags(doc: &Value) -> std::collections::BTreeSet<String> {
    tokens(doc["markdown"].as_str().unwrap_or_default())
        .into_iter()
        .filter_map(|(link, value, _)| (!link).then_some(value))
        .collect()
}

fn title_matches(doc: &Value, title: &str) -> bool {
    doc["title"].as_str().is_some_and(|name| name.to_lowercase() == title)
}

const CHANGES: &str = "docs/pending-notes.json";

fn finish_changes(store: &Store, batch: &Value) -> io::Result<()> {
    for doc in batch["records"].as_array().into_iter().flatten() {
        let file = path(&doc["id"])?;
        if store.read_json(&file)?.as_ref() != Some(doc) {
            save(store, doc)?;
        }
    }
    if let Some(templates) = batch.get("templates") {
        store.write_bytes_no_backup("docs/templates.json", &serde_json::to_vec(templates)?)?;
    }
    for id in batch["purge"].as_array().into_iter().flatten() {
        let file = path(id)?;
        store.remove(&file)?;
        let directory = store.resolve("docs")?;
        let prefix = format!("{}.json.bak.", id.as_str().unwrap());
        for entry in std::fs::read_dir(directory)? {
            let entry = entry?;
            if entry
                .file_name()
                .to_str()
                .and_then(|name| name.strip_prefix(&prefix))
                .is_some_and(|suffix| suffix.parse::<usize>().is_ok())
            {
                store.remove(&format!("docs/{}", entry.file_name().to_string_lossy()))?;
            }
        }
    }
    for id in batch["drawings"].as_array().into_iter().flatten() {
        let file = crate::drawings::path(id)?;
        store.remove(&file)?;
        for version in 1..=store.max_backups() {
            store.remove(&format!("{file}.bak.{version}"))?;
        }
        let _ = crate::drawings::remove_draft(store, id);
    }
    for asset in batch["assets"].as_array().into_iter().flatten() {
        let asset = asset
            .as_str()
            .filter(|asset| valid_asset(asset))
            .ok_or_else(|| invalid("Invalid asset"))?;
        store.remove(&format!("docs/assets/{asset}"))?;
    }
    store.remove(CHANGES)
}

fn commit_changes(store: &Store, batch: &Value) -> io::Result<()> {
    store.write_bytes_no_backup(CHANGES, &serde_json::to_vec(batch)?)?;
    finish_changes(store, batch)
}

pub(crate) fn valid_asset(asset: &str) -> bool {
    asset.split_once('.').is_some_and(|(id, ext)| {
        id.len() == 32
            && id.bytes().all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
            && matches!(ext, "png" | "jpg" | "gif" | "webp")
    })
}

pub(crate) fn strip_asset_prefix(reference: &str) -> Option<&str> {
    reference
        .strip_prefix("epoch-asset:")
        .or_else(|| reference.strip_prefix("dot-asset:"))
}

pub(crate) fn strip_draw_prefix(reference: &str) -> Option<&str> {
    reference
        .strip_prefix("epoch-draw:")
        .or_else(|| reference.strip_prefix("dot-draw:"))
}

pub(crate) fn asset_refs(text: &str) -> impl Iterator<Item = &str> {
    text.match_indices("epoch-asset:")
        .chain(text.match_indices("dot-asset:"))
        .filter_map(|(i, prefix)| asset_prefix(&text[i + prefix.len()..]))
}

fn asset_prefix(tail: &str) -> Option<&str> {
    [36, 37].into_iter().find_map(|length| {
        let asset = tail.get(..length)?;
        (valid_asset(asset) && !tail[length..].starts_with(|c: char| c.is_ascii_alphanumeric() || c == '_'))
            .then_some(asset)
    })
}

pub(crate) fn note_assets(doc: &Value) -> impl Iterator<Item = &str> {
    std::iter::once(doc)
        .chain(doc["revisions"].as_array().into_iter().flatten())
        .flat_map(|record| asset_refs(record["markdown"].as_str().unwrap_or_default()))
}

const BUILTINS: [(&str, &str, &str); 2] = [
    (
        "meeting",
        "Meeting notes",
        "# Meeting notes\n\n{{date}} · {{time}}\n\n## Attendees\n\n\n## Discussion\n\n\n## Actions\n\n- [ ] ",
    ),
    (
        "checklist",
        "Checklist",
        "# Checklist\n\n{{date}}\n\n- [ ] \n- [ ] \n- [ ] ",
    ),
];

fn templates(custom: Vec<Value>) -> impl Iterator<Item = Value> {
    BUILTINS
        .into_iter()
        .map(|(id, title, markdown)| json!({"id":id,"title":title,"markdown":markdown,"builtin":true}))
        .chain(custom)
}

fn template_fields(template: &Value, now: u64) -> io::Result<Value> {
    let seconds = (now / 1000) as libc::time_t;
    let mut local = std::mem::MaybeUninit::uninit();
    // localtime_r fills the caller-owned value on success.
    if unsafe { libc::localtime_r(&raw const seconds, local.as_mut_ptr()) }.is_null() {
        return Err(invalid("Cannot read local time"));
    }
    let local = unsafe { local.assume_init() };
    let date = format!(
        "{:04}-{:02}-{:02}",
        local.tm_year + 1900,
        local.tm_mon + 1,
        local.tm_mday
    );
    let time = format!("{:02}:{:02}", local.tm_hour, local.tm_min);
    let fill = |key| {
        template[key]
            .as_str()
            .unwrap_or_default()
            .replace("{{date}}", &date)
            .replace("{{time}}", &time)
    };
    Ok(json!({"title":fill("title"),"markdown":fill("markdown")}))
}

fn read_asset(store: &Store, asset: &str) -> io::Result<Vec<u8>> {
    use std::io::Read;
    let file = std::fs::File::open(store.resolve(&format!("docs/assets/{asset}"))?)?;
    let mut bytes = Vec::new();
    file.take(notes_image::MAX_BYTES as u64 + 1).read_to_end(&mut bytes)?;
    if bytes.len() > notes_image::MAX_BYTES {
        return Err(invalid("Image is too large"));
    }
    Ok(bytes)
}

fn expand_drawings_for_bundle(store: &Store, markdown: &str) -> String {
    let mut out = String::with_capacity(markdown.len());
    let mut rest = markdown;
    while let Some(pos) = rest.find("![") {
        let after = &rest[pos + 2..];
        let Some(mid) = after.find("](").filter(|&i| !after[..i].contains(['\n', ']'])) else {
            out.push_str(&rest[..pos + 2]);
            rest = after;
            continue;
        };
        let target = &after[mid + 2..];
        let matched = ["epoch-draw:", "dot-draw:"].into_iter().find_map(|prefix| {
            let tail = target.strip_prefix(prefix)?;
            let id = tail.get(..16)?;
            (valid_id(id) && tail[16..].starts_with(')')).then_some((id, 2 + mid + 2 + prefix.len() + 17))
        });
        if let Some((id, span)) = matched {
            out.push_str(&rest[..pos]);
            if let Ok(drawing) = crate::drawings::load(store, &json!(id))
                && let Some(preview) = drawing["preview"].as_str()
                && strip_asset_prefix(preview).is_some_and(valid_asset)
            {
                let alt = &after[..mid];
                out.push_str(&format!("![{alt}]({preview})"));
            }
            rest = &rest[pos + span..];
        } else {
            out.push_str(&rest[..pos + 2]);
            rest = after;
        }
    }
    out.push_str(rest);
    out
}

fn export(store: &Store, p: &Value) -> io::Result<()> {
    use std::os::unix::fs::DirBuilderExt;
    use std::path::Path;
    let text = markdown(&p["markdown"])?;
    if p["format"] != "markdown" {
        return Err(invalid("Export unavailable"));
    }
    let title: String = p["title"]
        .as_str()
        .unwrap_or_default()
        .chars()
        .map(|c| {
            if c.is_control() || "<>:\"/\\|?*".contains(c) {
                '_'
            } else {
                c
            }
        })
        .scan(0, |bytes, c| {
            *bytes += c.len_utf8();
            (*bytes <= 180).then_some(c)
        })
        .collect();
    let title = title.trim_matches(['.', ' ']);
    let title = if title.is_empty() { "Untitled" } else { title };
    let stem = title.split('.').next().unwrap().trim_end().to_ascii_uppercase();
    let reserved = matches!(stem.as_str(), "CON" | "NUL" | "AUX" | "PRN" | "CONIN$" | "CONOUT$")
        || stem
            .strip_prefix("COM")
            .or_else(|| stem.strip_prefix("LPT"))
            .is_some_and(|n| matches!(n, "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" | "¹" | "²" | "³"));
    let title = if reserved {
        format!("_{title}")
    } else {
        title.to_owned()
    };
    let destination = Path::new(
        p["destination"]
            .as_str()
            .ok_or_else(|| invalid("Missing export path"))?,
    );
    if !destination.is_absolute() || destination.parent().is_none() {
        return Err(invalid("Invalid export path"));
    }
    if p["folder"] != true {
        let file = destination
            .file_name()
            .and_then(|name| name.to_str())
            .ok_or_else(|| invalid("Invalid export file"))?;
        return Store::new(destination.parent().unwrap()).write_bytes_no_backup(file, text.as_bytes());
    }
    let text = expand_drawings_for_bundle(store, &text);
    let mut suffix = 0;
    let bundle = loop {
        let folder = destination.join(format!("{title}-{suffix}"));
        match std::fs::DirBuilder::new().mode(0o700).create(&folder) {
            Ok(()) => break folder,
            Err(error) if error.kind() == io::ErrorKind::AlreadyExists => suffix += 1,
            Err(error) => return Err(error),
        }
    };
    let output = Store::new(&bundle);
    let result = (|| {
        let mut cursor = 0usize;
        let mut exported = String::new();
        let mut copied = std::collections::HashSet::new();
        while cursor < text.len() {
            let next = ["epoch-asset:", "dot-asset:"]
                .into_iter()
                .filter_map(|prefix| text[cursor..].find(prefix).map(|pos| (cursor + pos, prefix)))
                .min_by_key(|(pos, _)| *pos);
            let Some((pos, prefix)) = next else {
                exported.push_str(&text[cursor..]);
                break;
            };
            exported.push_str(&text[cursor..pos]);
            let tail = &text[pos + prefix.len()..];
            if let Some(asset) = asset_prefix(tail) {
                if copied.insert(asset) {
                    output.write_bytes_no_backup(&format!("assets/{asset}"), &read_asset(store, asset)?)?;
                }
                exported.push_str("assets/");
            } else {
                exported.push_str(prefix);
            }
            cursor = pos + prefix.len();
        }
        output.write_bytes_no_backup(&format!("{title}.md"), exported.as_bytes())
    })();
    if result.is_err() {
        let _ = std::fs::remove_dir_all(bundle);
    }
    result
}

fn custom_templates(store: &Store) -> io::Result<Vec<Value>> {
    match store.read_json("docs/templates.json")? {
        Some(value) => value.as_array().cloned().ok_or_else(|| invalid("Invalid templates")),
        None if store.resolve("docs/templates.json")?.try_exists()? => Err(invalid("Cannot read templates")),
        None => Ok(Vec::new()),
    }
}

fn drawing_refs(doc: &Value) -> impl Iterator<Item = &str> {
    let markdown = doc["markdown"].as_str().unwrap_or_default();
    markdown
        .match_indices("epoch-draw:")
        .chain(markdown.match_indices("dot-draw:"))
        .filter_map(|(i, prefix)| {
            let tail = &markdown[i + prefix.len()..];
            let id = tail.get(..16)?;
            (valid_id(id)
                && !tail
                    .as_bytes()
                    .get(16)
                    .is_some_and(|b| b.is_ascii_alphanumeric() || *b == b'_'))
            .then_some(id)
        })
}

pub(crate) fn drawing_title(store: &Store, id: &Value) -> io::Result<Option<String>> {
    Ok(list(store)?
        .into_iter()
        .find(|doc| doc["kind"] == "drawing" && drawing_refs(doc).any(|drawing| *id == drawing))
        .and_then(|doc| doc["title"].as_str().map(str::to_owned)))
}

fn retired_drawings(
    store: &Store,
    removed: &[Value],
    templates: &[Value],
    old: &[Value],
    replacement: Option<&Value>,
) -> io::Result<Vec<Value>> {
    let retired: Vec<_> = old.iter().flat_map(drawing_refs).collect();
    if retired.is_empty() {
        return Ok(Vec::new());
    }
    let mut notes = list(store)?;
    notes.extend(records(store, true)?);
    let used: std::collections::HashSet<_> = notes
        .iter()
        .filter(|doc| !removed.contains(&doc["id"]) && replacement.is_none_or(|next| doc["id"] != next["id"]))
        .chain(templates)
        .chain(replacement)
        .flat_map(drawing_refs)
        .collect();
    Ok(retired
        .into_iter()
        .filter(|id| *id != crate::drawings::MAIN && *id != "b0a4d5b0a4d50000" && !used.contains(id))
        .map(|id| json!(id))
        .collect())
}

fn sweep_candidates(
    store: &Store,
    removed: &[Value],
    templates: &[Value],
    candidates: &[Value],
) -> io::Result<Vec<String>> {
    let mut remaining = list(store)?;
    remaining.extend(records(store, true)?);
    let mut retired: std::collections::BTreeSet<_> =
        candidates.iter().flat_map(note_assets).map(str::to_owned).collect();
    for entry in std::fs::read_dir(store.resolve("docs")?)? {
        let entry = entry?;
        let filename = entry.file_name();
        let Some((id, suffix)) = filename.to_str().and_then(|name| name.split_once(".json")) else {
            continue;
        };
        if !valid_id(id) {
            continue;
        }
        let backup = suffix
            .strip_prefix(".bak.")
            .is_some_and(|number| number.parse::<usize>().is_ok());
        if suffix.starts_with(".bad") {
            return Ok(Vec::new());
        }
        if !backup && !suffix.is_empty() {
            continue;
        }
        let Some(record) = store.read_json(&format!("docs/{}", filename.to_string_lossy()))? else {
            // An unreadable record may still own an asset.
            return Ok(Vec::new());
        };
        if record["id"] != id || !record["markdown"].is_string() {
            return Ok(Vec::new());
        }
        if backup {
            if removed.iter().any(|value| *value == id) {
                retired.extend(note_assets(&record).map(str::to_owned));
            } else {
                remaining.push(record);
            }
        }
    }
    let used: std::collections::HashSet<_> = remaining
        .iter()
        .filter(|doc| !removed.contains(&doc["id"]))
        .chain(templates)
        .flat_map(note_assets)
        .collect();
    let Ok(drawings) = crate::drawings::list(store) else {
        return Ok(Vec::new());
    };
    let mut drawing_assets = serde_json::to_string(&drawings)?;
    if let Some(library) = store.read_json("docs/drawings/library.json")? {
        drawing_assets.push_str(&serde_json::to_string(&library)?);
    } else if store.resolve("docs/drawings/library.json")?.try_exists()? {
        return Ok(Vec::new());
    }
    // A previous scene can still be recovered from its rolling backup.
    if let Ok(entries) = std::fs::read_dir(store.resolve("docs/drawings")?) {
        for entry in entries {
            let entry = entry?;
            let name = entry.file_name();
            if let Some(name) = name
                .to_str()
                .filter(|n| n.contains(".json.bak.") || n.contains(".json.bad"))
            {
                let Some(record) = store.read_json(&format!("docs/drawings/{name}"))? else {
                    return Ok(Vec::new());
                };
                drawing_assets.push_str(&serde_json::to_string(&record)?);
            }
        }
    }
    if let Ok(entries) = std::fs::read_dir(store.resolve("docs/drawings/drafts")?) {
        for entry in entries {
            let entry = entry?;
            let name = entry.file_name();
            if let Some(id) = name
                .to_str()
                .and_then(|n| n.strip_suffix(".json"))
                .filter(|id| crate::drawings::valid_id_str(id))
            {
                let Ok(draft) = crate::drawings::load_draft(store, &json!(id)) else {
                    return Ok(Vec::new());
                };
                if let Some(draft) = draft {
                    drawing_assets.push_str(&serde_json::to_string(&draft)?);
                }
            }
        }
    }
    let used_by_drawings: std::collections::HashSet<_> = asset_refs(&drawing_assets).collect();
    Ok(retired
        .into_iter()
        .filter(|asset| !used.contains(asset.as_str()) && !used_by_drawings.contains(asset.as_str()))
        .collect())
}

fn purge(store: &Store, deleted: &[Value]) -> io::Result<()> {
    if deleted.is_empty() {
        return Ok(());
    }
    let ids: Vec<_> = deleted.iter().map(|doc| doc["id"].clone()).collect();
    let assets = sweep_candidates(store, &ids, &custom_templates(store)?, deleted)?;
    let drawings = retired_drawings(store, &ids, &custom_templates(store)?, deleted, None)?;
    commit_changes(store, &json!({"purge": ids, "assets": assets, "drawings": drawings}))
}

fn save(store: &Store, doc: &Value) -> io::Result<()> {
    store.write_json(&path(&doc["id"])?, doc)
}

fn placement(item: &mut Value, key: &str, parent: &Value, order: &Value) {
    if item[key] != *parent {
        item[key] = parent.clone();
        item["placementVersion"] = json!(item["placementVersion"].as_u64().unwrap_or_default().saturating_add(1));
    }
    if order.is_i64() {
        item["order"] = order.clone();
    }
}

pub(crate) fn check_folder(folders: &[Value], parent: &Value, id: &Value) -> io::Result<()> {
    let mut ancestor = parent;
    for _ in 0..8 {
        if ancestor.is_null() {
            return Ok(());
        }
        if ancestor == id {
            break;
        }
        ancestor = &folders
            .iter()
            .find(|f| f["id"] == *ancestor)
            .ok_or_else(|| invalid("Folder not found"))?["parentId"];
    }
    Err(invalid("Invalid folder nesting"))
}

// A batch contains placement metadata only. Replay it before serving any request,
// so retrying after an interrupted write cannot overwrite note text or history.
const PENDING: &str = "docs/pending-placement.json";

fn finish_placement(store: &Store, batch: &Value) -> io::Result<()> {
    for entry in batch["docs"]
        .as_array()
        .ok_or_else(|| invalid("Invalid pending placement"))?
    {
        let file = path(&entry["id"])?;
        let mut doc = store
            .read_json(&file)?
            .ok_or_else(|| invalid("Missing note in pending placement"))?;
        if ["folderId", "placementVersion", "order"]
            .iter()
            .any(|key| doc[*key] != entry[*key])
        {
            for key in ["folderId", "placementVersion", "order"] {
                doc[key] = entry[key].clone();
            }
            save(store, &doc)?;
        }
    }
    if let Some(tree) = batch.get("tree") {
        store.write_json("docs/folders.json", tree)?;
    }
    store.remove(PENDING)
}

fn placement_record(doc: &Value) -> Value {
    json!({"id":doc["id"], "folderId":doc["folderId"], "placementVersion":doc["placementVersion"], "order":doc["order"]})
}

pub(crate) fn recover(store: &Store) -> io::Result<()> {
    crate::drawings::recover(store)?;
    if let Some(batch) = store.read_json(PENDING)? {
        finish_placement(store, &batch)?;
    }
    match store.read_json(CHANGES)? {
        Some(batch) if batch.is_object() => finish_changes(store, &batch)?,
        _ if store.resolve(CHANGES)?.try_exists()? => return Err(invalid("Cannot read pending Notes changes")),
        _ => {}
    }
    Ok(())
}

pub fn call(store: &Store, method: &str, p: &Value) -> io::Result<Value> {
    recover(store)?;
    if !p.is_null() && !p.is_object() {
        return Err(invalid("Invalid Notes request"));
    }
    if let Some(order) = p.get("order")
        && order.as_u64().is_none_or(|n| n > 9_007_199_254_740_991)
    {
        return Err(invalid("Invalid order"));
    }
    if let Some(query) = p.get("query")
        && query.as_str().is_none_or(|s| s.encode_utf16().count() > 200)
    {
        return Err(invalid("Invalid search"));
    }
    let mut pending_docs = Vec::new();
    let mut tree = load_folders_tree(store)?;
    let folders = tree
        .get_mut("folders")
        .and_then(Value::as_array_mut)
        .ok_or_else(|| invalid("Invalid folder list"))?;
    let now = now_ms();
    let trashed = records(store, true)?;
    let (expired, trashed): (Vec<_>, Vec<_>) = trashed.into_iter().partition(|doc| {
        doc["deletedAt"]
            .as_u64()
            .is_some_and(|at| now.saturating_sub(at) >= 30 * 86_400_000)
    });
    purge(store, &expired)?;
    let id = &p["id"];
    let mut reply = json!({"ok": true});
    match method {
        "workspace" => {}
        "preferences" => {
            if p.get("width").is_some_and(|v| !v.is_u64())
                || p.get("sort")
                    .is_some_and(|v| !matches!(v.as_str(), Some("updated" | "manual")))
                || p.get("collapsed").is_some_and(|v| {
                    v.as_array()
                        .is_none_or(|a| a.len() > 500 || !a.iter().all(|v| v.as_str().is_some_and(valid_id)))
                })
            {
                return Err(invalid("Invalid Notes preferences"));
            }
            for key in ["autoSort", "sidebarHidden"] {
                if p.get(key).is_some_and(|v| !v.is_boolean()) {
                    return Err(invalid("Invalid Notes preference"));
                }
                if p[key].is_boolean() {
                    tree["preferences"][key] = p[key].clone();
                }
            }
            if let Some(width) = p["width"].as_u64() {
                tree["preferences"]["width"] = json!(width.clamp(200, 420));
            }
            if matches!(p["sort"].as_str(), Some("updated" | "manual")) {
                tree["preferences"]["sort"] = p["sort"].clone();
            }
            if let Some(ids) = p["collapsed"].as_array() {
                tree["preferences"]["collapsed"] = json!(
                    ids.iter()
                        .take(500)
                        .filter(|id| id.as_str().is_some_and(valid_id))
                        .collect::<Vec<_>>()
                );
            }
        }
        "list" => {
            let query = p["query"].as_str().unwrap_or_default().trim().to_lowercase();
            let docs: Vec<_> = list(store)?
                .into_iter()
                .filter_map(|mut doc| {
                    let tags = tags(&doc);
                    if !query.strip_prefix('#').map_or_else(
                        || {
                            doc["title"]
                                .as_str()
                                .is_some_and(|title| title.to_lowercase().contains(&query))
                        },
                        |tag| tags.contains(tag),
                    ) {
                        return None;
                    }
                    let drawing = (doc["kind"] == "drawing")
                        .then(|| drawing_refs(&doc).next().map(str::to_owned))
                        .flatten();
                    let fields = doc.as_object_mut()?;
                    for field in ["markdown", "revisions", "folderSuggestion"] {
                        fields.remove(field);
                    }
                    if let Some(id) = drawing {
                        doc["drawing"] = json!(id);
                    }
                    doc["tags"] = json!(tags);
                    Some(doc)
                })
                .collect();
            reply["docs"] = json!(docs);
        }
        "tags" => {
            let mut counts = std::collections::BTreeMap::new();
            for doc in list(store)? {
                for tag in tags(&doc) {
                    *counts.entry(tag).or_insert(0) += 1;
                }
            }
            reply["tags"] = json!(
                counts
                    .into_iter()
                    .map(|(tag, count)| json!({"tag": tag, "count": count}))
                    .collect::<Vec<_>>()
            );
        }
        "trash" => {
            let mut docs = trashed;
            docs.sort_by_key(|doc| std::cmp::Reverse(doc["deletedAt"].as_u64()));
            reply["docs"] = json!(
                docs.iter()
                    .map(|doc| json!({"id":doc["id"], "title":doc["title"], "deletedAt":doc["deletedAt"]}))
                    .collect::<Vec<_>>()
            );
        }
        "hard-delete" | "empty-trash" | "trash-restore" => {
            if method != "trash-restore" && p["confirmed"] != true {
                return Err(invalid("Confirmation required"));
            }
            if method == "empty-trash" {
                purge(store, &trashed)?;
            } else {
                let mut doc = trashed
                    .into_iter()
                    .find(|doc| doc["id"] == *id)
                    .ok_or_else(|| invalid("Note is not in Trash"))?;
                if method == "hard-delete" {
                    purge(store, &[doc])?;
                } else {
                    if list(store)?.len() >= 1000 {
                        return Err(invalid("Notes is full"));
                    }
                    doc.as_object_mut().unwrap().remove("deletedAt");
                    if check_folder(folders, &doc["folderId"], &Value::Null).is_err() {
                        placement(&mut doc, "folderId", &Value::Null, &Value::Null);
                    }
                    save(store, &doc)?;
                    reply["doc"] = doc;
                }
            }
        }
        "drawing-read" => {
            let drawing = crate::drawings::load(store, id)?;
            reply["url"] = if drawing["preview"].is_string() {
                call(store, "image-read", &json!({"reference":drawing["preview"]}))?["url"].clone()
            } else {
                Value::Null
            };
        }
        "drawing-open" => {
            if id == crate::drawings::MAIN {
                crate::drawings::create(store, id)?;
            } else {
                crate::drawings::load(store, id)?;
            }
            reply["id"] = id.clone();
        }
        "drawing-create" => return crate::drawings::call(store, "create", p),
        "drawing-rename" => {
            let doc = list(store)?
                .into_iter()
                .find(|doc| doc["kind"] == "drawing" && drawing_refs(doc).any(|drawing| *id == drawing))
                .ok_or_else(|| invalid("Drawing note not found"))?;
            return call(
                store,
                "update",
                &json!({"id":doc["id"], "expected":doc["updatedAt"], "title":p["title"]}),
            );
        }
        "export" => export(store, p)?,
        "image-add" => {
            let note = store
                .read_json(&path(id)?)?
                .filter(|doc| doc["id"] == *id && doc["deletedAt"].is_null());
            if note.is_none() {
                return Err(invalid("Note not found"));
            }
            let bytes = p["bytes"]
                .as_str()
                .filter(|bytes| bytes.len() <= notes_image::MAX_BYTES.div_ceil(3) * 4)
                .ok_or_else(|| invalid("Image is too large"))?;
            let bytes = STANDARD.decode(bytes).map_err(|_| invalid("Invalid image"))?;
            reply["reference"] = json!(store_image(store, &bytes)?);
        }
        "image-read" => {
            let asset = p["reference"]
                .as_str()
                .and_then(strip_asset_prefix)
                .filter(|asset| valid_asset(asset))
                .ok_or_else(|| invalid("Invalid image reference"))?;
            let mime = asset.split_once('.').unwrap().1;
            let mime = if mime == "jpg" { "jpeg" } else { mime };
            reply["url"] = json!(format!(
                "data:image/{mime};base64,{}",
                STANDARD.encode(read_asset(store, asset)?)
            ));
        }
        "templates" => reply["templates"] = json!(templates(custom_templates(store)?).collect::<Vec<_>>()),
        "template-save" | "template-rename" | "template-delete" => {
            let mut rows = custom_templates(store)?;
            let mut assets = Vec::new();
            let mut drawings = Vec::new();
            if method == "template-save" {
                let doc = store
                    .read_json(&path(id)?)?
                    .filter(|doc| doc["id"] == *id && doc["deletedAt"].is_null())
                    .ok_or_else(|| invalid("Note not found"))?;
                let title = name(p.get("title").unwrap_or(&doc["title"]), 200)?;
                let id = (now..)
                    .map(|n| format!("{n:016x}"))
                    .find(|id| !rows.iter().any(|row| row["id"] == *id))
                    .unwrap();
                let row = json!({"id":id,"title":title,"markdown":doc["markdown"]});
                rows.push(row.clone());
                reply["template"] = row;
            } else {
                let at = rows
                    .iter()
                    .position(|row| row["id"] == *id)
                    .ok_or_else(|| invalid("Invalid template"))?;
                if method == "template-delete" {
                    if p["confirmed"] != true {
                        return Err(invalid("Confirmation required"));
                    }
                    let removed = rows.remove(at);
                    assets = sweep_candidates(store, &[], &rows, std::slice::from_ref(&removed))?;
                    drawings = retired_drawings(store, &[], &rows, &[removed], None)?;
                } else {
                    rows[at]["title"] = json!(name(&p["title"], 200)?);
                }
            }
            if rows.len() > 100 || serde_json::to_vec(&rows)?.len() > 20 * 1024 * 1024 {
                return Err(invalid("Templates storage is full"));
            }
            commit_changes(store, &json!({"templates":rows,"assets":assets,"drawings":drawings}))?;
        }
        "create" | "template-create" => {
            check_folder(folders, &p["folderId"], &Value::Null)?;
            let docs = list(store)?;
            if docs.len() >= 1000 {
                return Err(invalid("Notes is full"));
            }
            let fields = if method == "template-create" {
                let template = templates(custom_templates(store)?)
                    .find(|row| row["id"] == *id)
                    .ok_or_else(|| invalid("Invalid template"))?;
                template_fields(&template, now)?
            } else {
                p.clone()
            };
            let title = name(&fields["title"], 200)?;
            let markdown = markdown(&fields["markdown"])?;
            let drawing_kind = if let Some(kind) = fields.get("kind").filter(|v| !v.is_null()) {
                if kind != "drawing"
                    || !markdown
                        .strip_prefix("![](")
                        .and_then(|s| s.strip_suffix(')'))
                        .and_then(strip_draw_prefix)
                        .is_some_and(valid_id)
                {
                    return Err(invalid("Invalid doc"));
                }
                true
            } else {
                false
            };
            let mut candidate = now;
            let id = loop {
                let id = json!(format!("{candidate:016x}"));
                if !store.resolve(&path(&id)?)?.try_exists()? {
                    break id;
                }
                candidate += 1;
            };
            let mut doc = json!({"id": id, "title": title, "markdown": markdown, "by": "owner",
                "createdAt": now, "updatedAt": now, "folderId": p["folderId"], "placementVersion": 0,
                "order": next_order(&docs), "pinned": false, "revisions": []});
            if drawing_kind {
                doc["kind"] = json!("drawing");
            }
            save(store, &doc)?;
            reply["doc"] = doc;
        }
        "get" | "update" | "restore" | "move" | "order" | "delete" | "pin" | "linked-from" => {
            let file = path(id)?;
            let doc = store
                .read_json(&file)?
                .filter(|d| d["id"] == *id && d["deletedAt"].is_null());
            let Some(mut doc) = doc else {
                return Ok(json!({"ok":false,"error":"missing","message":"Note was deleted"}));
            };
            match method {
                "get" => reply["canSave"] = json!(true),
                "pin" => {
                    if !p["pinned"].is_boolean() {
                        return Err(invalid("Invalid pin"));
                    }
                    doc["pinned"] = p["pinned"].clone();
                    save(store, &doc)?;
                }
                "linked-from" => {
                    let links: Vec<_> = collect_linked_referrers(store, &doc)?
                        .into_iter()
                        .map(|(ref_id, ref_title)| json!({"id": ref_id, "title": ref_title}))
                        .collect();
                    return Ok(json!({"ok":true,"docs":links}));
                }
                "delete" => {
                    if p["expected"] != doc["updatedAt"] {
                        return Ok(
                            json!({"ok":false, "error":"conflict", "message":"Note changed. Review it before deleting"}),
                        );
                    }
                    doc["deletedAt"] = json!(now);
                    save(store, &doc)?;
                    reply["undo"] = id.clone();
                    return Ok(reply);
                }
                "move" | "order" => {
                    check_placement(&doc, p)?;
                    let parent = if method == "move" {
                        p["folderId"].clone()
                    } else {
                        doc["folderId"].clone()
                    };
                    check_folder(folders, &parent, &Value::Null)?;
                    placement(&mut doc, "folderId", &parent, &p["order"]);
                    save(store, &doc)?;
                }
                _ => {
                    if doc["updatedAt"] != p["expected"] {
                        return Ok(
                            json!({"ok": false, "error": "conflict", "message": "Note changed. Your edits are kept"}),
                        );
                    }
                    if doc["kind"] == "drawing"
                        && method == "update"
                        && p.get("markdown").is_some_and(|v| !v.is_null() && *v != doc["markdown"])
                    {
                        return Err(invalid("Invalid doc update"));
                    }
                    let source = if method == "restore" {
                        let index = p["index"].as_u64().ok_or_else(|| invalid("Invalid version"))? as usize;
                        doc["revisions"]
                            .get(index)
                            .cloned()
                            .ok_or_else(|| invalid("Version not found"))?
                    } else {
                        p.clone()
                    };
                    let title = name(source.get("title").unwrap_or(&doc["title"]), 200)?.to_owned();
                    let markdown = markdown(source.get("markdown").unwrap_or(&doc["markdown"]))?.to_owned();
                    if doc["title"] != title || doc["markdown"] != markdown {
                        let mut linked_prevs = Vec::new();
                        let (updated, refreshed) =
                            apply_doc_revision(store, doc, &title, &markdown, "owner", now, None, &mut linked_prevs)?;
                        doc = updated;
                        if refreshed {
                            reply["refreshAll"] = json!(true);
                        }
                    }
                }
            }
            reply["doc"] = doc;
        }
        "folder-create" | "folder-update" => {
            let creating = method == "folder-create";
            let index = folders.iter().position(|f| f["id"] == *id);
            let mut folder = if creating {
                if folders.len() >= 500 {
                    return Err(invalid("Too many folders"));
                }
                let folder_id = (now..)
                    .map(|n| format!("{n:016x}"))
                    .find(|candidate| !folders.iter().any(|f| f["id"] == candidate.as_str()))
                    .unwrap();
                json!({"id": folder_id, "parentId": p["parentId"], "name": "", "createdAt": now,
                    "order": next_order(folders), "placementVersion": 0})
            } else {
                folders
                    .get(index.ok_or_else(|| invalid("Folder not found"))?)
                    .unwrap()
                    .clone()
            };
            check_placement(&folder, p)?;
            let parent = p.get("parentId").unwrap_or(&folder["parentId"]).clone();
            check_folder(folders, &parent, &folder["id"])?;
            let title = name(p.get("name").unwrap_or(&folder["name"]), 100)?.to_owned();
            if folders.iter().any(|f| {
                f["id"] != folder["id"]
                    && f["parentId"] == parent
                    && f["name"]
                        .as_str()
                        .is_some_and(|s| s.to_lowercase() == title.to_lowercase())
            }) {
                return Err(invalid("A folder already has that name"));
            }
            placement(&mut folder, "parentId", &parent, &p["order"]);
            folder["name"] = json!(title);
            if creating {
                folders.push(folder.clone());
            } else if let Some(index) = index {
                folders[index] = folder.clone();
            }
            reply["folder"] = folder;
        }
        "folder-delete" => {
            let index = folders
                .iter()
                .position(|f| f["id"] == *id)
                .ok_or_else(|| invalid("Folder not found"))?;
            let parent = folders[index]["parentId"].clone();
            for mut doc in list(store)?.into_iter().filter(|doc| doc["folderId"] == *id) {
                placement(&mut doc, "folderId", &parent, &Value::Null);
                pending_docs.push(placement_record(&doc));
            }
            folders.remove(index);
            for index in 0..folders.len() {
                if folders[index]["parentId"] != *id {
                    continue;
                }
                let base = folders[index]["name"].as_str().unwrap_or("Folder").to_owned();
                let mut title = base.clone();
                let mut suffix = 2;
                while folders.iter().any(|f| {
                    f["parentId"] == parent
                        && f["name"]
                            .as_str()
                            .is_some_and(|s| s.to_lowercase() == title.to_lowercase())
                }) {
                    title = format!("{base} ({suffix})");
                    suffix += 1;
                }
                placement(&mut folders[index], "parentId", &parent, &Value::Null);
                folders[index]["name"] = json!(title);
            }
        }
        "reorder" => {
            let ids = p["ids"].as_array().ok_or_else(|| invalid("Invalid order"))?;
            let parent = &p["parentId"];
            let is_doc = match p["kind"].as_str() {
                Some("doc") => true,
                Some("folder") => false,
                _ => return Err(invalid("Invalid order")),
            };
            if ids.is_empty() || ids.len() > if is_doc { 1000 } else { 500 } {
                return Err(invalid("Invalid order"));
            }
            let mut docs = if is_doc { list(store)? } else { Vec::new() };
            check_folder(folders, parent, &Value::Null)?;
            let items = if is_doc { &mut docs } else { folders };
            let key = if is_doc { "folderId" } else { "parentId" };
            if items
                .iter()
                .any(|item| item[key] == *parent && !ids.contains(&item["id"]))
            {
                return Err(invalid("Folder contents changed"));
            }
            let mut seen = std::collections::HashSet::new();
            for (order, id) in ids.iter().enumerate() {
                if !seen.insert(id) {
                    return Err(invalid("Duplicate item"));
                }
                let key = if is_doc { "folderId" } else { "parentId" };
                let item = items
                    .iter_mut()
                    .find(|item| item["id"] == *id)
                    .ok_or_else(|| invalid("Item is no longer in this folder"))?;
                placement(item, key, parent, &json!(order));
            }
            if is_doc {
                for doc in docs.iter().filter(|doc| seen.contains(&doc["id"])) {
                    pending_docs.push(placement_record(doc));
                }
            }
        }
        _ => return Err(invalid("Unknown Notes method")),
    }
    if matches!(
        method,
        "preferences" | "folder-create" | "folder-update" | "folder-delete"
    ) || (method == "reorder" && p["kind"] == "folder")
    {
        let folders = tree["folders"].as_array().unwrap();
        for folder in folders {
            check_folder(folders, &folder["parentId"], &folder["id"])?;
        }
        if pending_docs.is_empty() {
            store.write_json("docs/folders.json", &tree)?;
        } else {
            let batch = json!({"docs":pending_docs,"tree":tree});
            store.write_json(PENDING, &batch)?;
            finish_placement(store, &batch)?;
        }
    } else if !pending_docs.is_empty() {
        let batch = json!({"docs":pending_docs});
        store.write_json(PENDING, &batch)?;
        finish_placement(store, &batch)?;
    }
    if matches!(method, "workspace" | "preferences") {
        reply["folders"] = tree["folders"].clone();
        reply["preferences"] = tree["preferences"].clone();
        reply["canMeetings"] = json!(false);
    }
    Ok(reply)
}

fn revise(doc: &mut Value, title: &str, markdown: &str, now: u64) {
    let old = json!({"title": doc["title"], "markdown": doc["markdown"], "at": doc["updatedAt"], "by": doc["by"]});
    let mut revisions = doc["revisions"].as_array().cloned().unwrap_or_default();
    if let [.., a, b] = revisions.as_slice()
        && a["by"] == old["by"]
        && b["by"] == old["by"]
        && b["at"]
            .as_u64()
            .unwrap_or_default()
            .saturating_sub(a["at"].as_u64().unwrap_or_default())
            < 600_000
    {
        revisions.pop();
    }
    revisions.push(old);
    if revisions.len() > 30 {
        revisions.drain(..revisions.len() - 30);
    }
    doc["revisions"] = json!(revisions);
    doc["title"] = json!(title);
    doc["markdown"] = json!(markdown);
    doc["updatedAt"] = json!(now.max(doc["updatedAt"].as_u64().unwrap_or_default().saturating_add(1)));
}

fn next_order(items: &[Value]) -> i64 {
    items
        .iter()
        .filter_map(|item| item["order"].as_i64())
        .max()
        .unwrap_or(-1)
        .saturating_add(1)
}

fn markdown(value: &Value) -> io::Result<&str> {
    value
        .as_str()
        .filter(|s| !s.contains('\0') && s.len() <= 1024 * 1024)
        .ok_or_else(|| invalid("Invalid Markdown"))
}

fn check_placement(item: &Value, p: &Value) -> io::Result<()> {
    if p.get("expectedPlacement")
        .is_some_and(|v| *v != item["placementVersion"])
        || p.get("expectedFolder").is_some_and(|v| *v != item["folderId"])
    {
        return Err(invalid("Item has moved"));
    }
    Ok(())
}

pub(crate) fn store_image(store: &Store, bytes: &[u8]) -> io::Result<String> {
    let (ext, bytes) = notes_image::strip(bytes)?;
    let asset = new_asset_name(store, ext)?;
    store.write_bytes_no_backup(&format!("docs/assets/{asset}"), &bytes)?;
    Ok(format!("epoch-asset:{asset}"))
}

pub(crate) fn new_asset_name(store: &Store, ext: &str) -> io::Result<String> {
    let mut sequence = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_nanos();
    loop {
        let asset = format!("{sequence:032x}.{ext}");
        if !store.resolve(&format!("docs/assets/{asset}"))?.try_exists()? {
            return Ok(asset);
        }
        sequence += 1;
    }
}

fn load_folders_tree(store: &Store) -> io::Result<Value> {
    match store.read_json("docs/folders.json")? {
        Some(tree) => Ok(tree),
        None if store.resolve("docs/folders.json")?.try_exists()? => Err(invalid("Cannot read Notes folders")),
        None => Ok(json!({
            "folders": [],
            "preferences": {
                "autoSort": false,
                "collapsed": [],
                "sidebarHidden": false,
                "width": 260,
                "sort": "updated"
            }
        })),
    }
}

pub(crate) fn folder_path(folders: &[Value], folder_id: &str) -> Option<String> {
    let mut parts = Vec::new();
    let mut cur = folder_id;
    for _ in 0..8 {
        let folder = folders.iter().find(|f| f["id"].as_str() == Some(cur))?;
        let part = folder["name"].as_str()?;
        parts.push(part);
        match folder["parentId"].as_str() {
            Some(parent) if !parent.is_empty() => cur = parent,
            _ => break,
        }
    }
    parts.reverse();
    Some(parts.join("/"))
}

fn normalize_folder_path(raw: &str) -> io::Result<String> {
    let segments: Vec<&str> = raw.split('/').map(str::trim).collect();
    if segments.is_empty() || segments.len() > 3 || segments.iter().any(|s| s.is_empty()) {
        return Err(invalid("Invalid folder path"));
    }
    let mut out = Vec::with_capacity(segments.len());
    for seg in segments {
        let seg_val = json!(seg);
        out.push(name(&seg_val, 100)?.to_owned());
    }
    Ok(out.join("/"))
}

fn collect_linked_referrers(store: &Store, doc: &Value) -> io::Result<Vec<(String, String)>> {
    let title = doc["title"].as_str().unwrap_or_default().to_lowercase();
    let id = &doc["id"];
    let docs = list(store)?;
    if !docs
        .iter()
        .find(|row| title_matches(row, &title))
        .is_some_and(|row| row["id"] == *id)
    {
        return Ok(Vec::new());
    }
    Ok(docs
        .into_iter()
        .filter(|row| {
            row["id"] != *id
                && tokens(row["markdown"].as_str().unwrap_or_default())
                    .iter()
                    .any(|(link, value, _)| *link && *value == title)
        })
        .filter_map(|row| {
            let rid = row["id"].as_str()?.to_owned();
            let rtitle = row["title"].as_str().unwrap_or_default().to_owned();
            Some((rid, rtitle))
        })
        .collect())
}

fn apply_doc_revision(
    store: &Store,
    mut doc: Value,
    title: &str,
    markdown: &str,
    author: &str,
    now: u64,
    allowed_linked: Option<&HashSet<String>>,
    linked_prevs: &mut Vec<(String, String, String, String)>,
) -> io::Result<(Value, bool)> {
    let old_title = doc["title"].as_str().unwrap_or_default().to_lowercase();
    let id = doc["id"].clone();
    let mut rewritten = Vec::new();
    if doc["title"] != title {
        let docs = list(store)?;
        if docs
            .iter()
            .find(|row| title_matches(row, &old_title))
            .is_some_and(|row| row["id"] == id)
        {
            let escaped: String = title
                .chars()
                .flat_map(|c| matches!(c, '\\' | '[' | ']').then_some('\\').into_iter().chain([c]))
                .collect();
            let replacement = format!("[[{escaped}]]");
            for mut row in docs.into_iter().filter(|row| row["id"] != id) {
                let Some(row_id) = row["id"].as_str().map(str::to_owned) else {
                    continue;
                };
                let mut text = row["markdown"].as_str().unwrap_or_default().to_owned();
                let mut changed = false;
                for (link, value, range) in tokens(&text).into_iter().rev() {
                    if link && value == old_title {
                        text.replace_range(range, &replacement);
                        changed = true;
                    }
                }
                if changed {
                    if let Some(allowed) = allowed_linked
                        && !allowed.contains(&row_id)
                    {
                        return Err(invalid("Linked note edit requires consent"));
                    }
                    self::markdown(&json!(text))?;
                    let row_title = row["title"].as_str().unwrap_or_default().to_owned();
                    let row_prev_md = row["markdown"].as_str().unwrap_or_default().to_owned();
                    let row_prev_by = row["by"].as_str().unwrap_or("owner").to_owned();
                    revise(&mut row, &row_title, &text, now);
                    row["by"] = json!(author);
                    linked_prevs.push((row_id, row_title, row_prev_md, row_prev_by));
                    rewritten.push(row);
                }
            }
        }
    }
    let old = doc.clone();
    revise(&mut doc, title, markdown, now);
    doc["by"] = json!(author);
    let drawings = retired_drawings(store, &[], &custom_templates(store)?, &[old], Some(&doc))?;
    let refresh_all = !rewritten.is_empty() || !drawings.is_empty();
    if !refresh_all {
        save(store, &doc)?;
    } else {
        rewritten.push(doc.clone());
        commit_changes(store, &json!({"records": rewritten, "drawings": drawings}))?;
    }
    Ok((doc, refresh_all))
}

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "camelCase")]
pub(crate) enum NoteUndoPayload {
    Created {
        id: String,
    },
    Updated {
        id: String,
        prev_title: String,
        prev_markdown: String,
        prev_by: String,
        linked_prevs: Vec<(String, String, String, String)>,
    },
    Moved {
        id: String,
        prev_folder_id: Value,
        prev_suggestion: Value,
    },
}

pub(crate) fn ai_list(store: &Store, query: Option<&str>) -> io::Result<Value> {
    recover(store)?;
    let tree = load_folders_tree(store)?;
    let folders = tree["folders"].as_array().cloned().unwrap_or_default();
    let auto_sort = tree["preferences"]["autoSort"] == true;
    let q = query.unwrap_or_default().trim().to_lowercase();
    if q.encode_utf16().count() > 200 {
        return Err(invalid("Invalid search"));
    }
    let docs: Vec<Value> = list(store)?
        .into_iter()
        .filter_map(|doc| {
            let doc_tags = tags(&doc);
            if !q.strip_prefix('#').map_or_else(
                || {
                    doc["title"]
                        .as_str()
                        .is_some_and(|title| title.to_lowercase().contains(&q))
                },
                |tag| doc_tags.contains(tag),
            ) {
                return None;
            }
            Some(json!({
                "id": doc["id"],
                "title": doc["title"],
                "folderId": doc["folderId"],
                "updatedAt": doc["updatedAt"],
                "tags": doc_tags,
            }))
        })
        .collect();
    let folder_list: Vec<Value> = folders
        .iter()
        .filter_map(|f| {
            let fid = f["id"].as_str()?;
            let fname = f["name"].as_str()?;
            let path = folder_path(&folders, fid)?;
            Some(json!({"name": fname, "path": path}))
        })
        .collect();
    Ok(json!({
        "docs": docs,
        "folders": folder_list,
        "autoSort": auto_sort,
    }))
}

pub(crate) fn ai_get(store: &Store, id: &str) -> io::Result<Value> {
    recover(store)?;
    let file = path(&json!(id))?;
    store
        .read_json(&file)?
        .filter(|d| d["id"] == id && d["deletedAt"].is_null())
        .ok_or_else(|| invalid("Note not found"))
}

pub(crate) fn ai_linked_from(store: &Store, id: &str) -> io::Result<Vec<(String, String)>> {
    let doc = ai_get(store, id)?;
    collect_linked_referrers(store, &doc)
}

pub(crate) fn ai_placement(
    store: &Store,
    folder: Option<&str>,
    suggest_folder: Option<&str>,
) -> io::Result<(Value, Option<String>)> {
    let tree = load_folders_tree(store)?;
    if tree["preferences"]["autoSort"] != true {
        return Ok((Value::Null, None));
    }
    let folders = tree["folders"]
        .as_array()
        .ok_or_else(|| invalid("Invalid folder list"))?;
    if let Some(raw) = folder.map(str::trim).filter(|s| !s.is_empty()) {
        let wanted = normalize_folder_path(raw)?;
        let found = folders
            .iter()
            .find(|f| {
                f["id"]
                    .as_str()
                    .and_then(|id| folder_path(folders, id))
                    .is_some_and(|p| p == wanted)
            })
            .ok_or_else(|| invalid("Folder not found. Pick a path from doc_list or use suggest_folder."))?;
        return Ok((found["id"].clone(), None));
    }
    if let Some(raw) = suggest_folder.map(str::trim).filter(|s| !s.is_empty()) {
        let wanted = normalize_folder_path(raw)?;
        if let Some(existing) = folders.iter().find(|f| {
            f["id"]
                .as_str()
                .and_then(|id| folder_path(folders, id))
                .is_some_and(|p| p == wanted)
        }) {
            return Ok((existing["id"].clone(), None));
        }
        return Ok((Value::Null, Some(wanted)));
    }
    Ok((Value::Null, None))
}

pub(crate) fn ai_create(
    store: &Store,
    title_raw: &str,
    markdown_raw: &str,
    folder: Option<&str>,
    suggest_folder: Option<&str>,
    chat_id: &str,
) -> io::Result<(Value, NoteUndoPayload)> {
    recover(store)?;
    let docs = list(store)?;
    if docs.len() >= 1000 {
        return Err(invalid("Notes is full"));
    }
    let title = name(&json!(title_raw), 200)?.to_owned();
    let markdown = self::markdown(&json!(markdown_raw))?.to_owned();
    let (folder_id, suggestion) = ai_placement(store, folder, suggest_folder)?;
    let now = now_ms();
    let mut candidate = now;
    let id_str = loop {
        let cand = format!("{candidate:016x}");
        if !store.resolve(&format!("docs/{cand}.json"))?.try_exists()? {
            break cand;
        }
        candidate += 1;
    };
    let mut doc = json!({
        "id": id_str,
        "title": title,
        "markdown": markdown,
        "by": "ai",
        "chatId": chat_id,
        "createdAt": now,
        "updatedAt": now,
        "folderId": folder_id,
        "placementVersion": 0,
        "order": next_order(&docs),
        "pinned": false,
        "revisions": [],
    });
    if let Some(ref s) = suggestion {
        doc["folderSuggestion"] = json!(s);
    }
    save(store, &doc)?;
    let mut out = json!({
        "id": id_str,
        "title": doc["title"],
        "link": format!("epoch://docs/{id_str}"),
        "folderId": doc["folderId"],
    });
    if let Some(s) = suggestion {
        out["suggest_folder"] = json!(s);
        out["approval"] = json!("Owner approval required in Notes");
    }
    Ok((out, NoteUndoPayload::Created { id: id_str }))
}

pub(crate) fn ai_update(
    store: &Store,
    id: &str,
    title_opt: Option<&str>,
    markdown_opt: Option<&str>,
    append_opt: Option<&str>,
    allowed_linked: &HashSet<String>,
) -> io::Result<(Value, NoteUndoPayload)> {
    if markdown_opt.is_some() && append_opt.is_some() {
        return Err(invalid("Specify either markdown or append, not both"));
    }
    if title_opt.is_none() && markdown_opt.is_none() && append_opt.is_none() {
        return Err(invalid("Specify at least one change"));
    }
    recover(store)?;
    let doc = ai_get(store, id)?;
    if doc["kind"] == "drawing" && (markdown_opt.is_some() || append_opt.is_some()) {
        return Err(invalid("Cannot edit drawing Markdown directly"));
    }
    let prev_title = doc["title"].as_str().unwrap_or_default().to_owned();
    let prev_markdown = doc["markdown"].as_str().unwrap_or_default().to_owned();
    let prev_by = doc["by"].as_str().unwrap_or("owner").to_owned();
    let next_title = match title_opt {
        Some(t) => name(&json!(t), 200)?.to_owned(),
        None => prev_title.clone(),
    };
    let next_markdown = if let Some(md) = markdown_opt {
        self::markdown(&json!(md))?.to_owned()
    } else if let Some(extra) = append_opt {
        let combined = format!("{prev_markdown}{extra}");
        self::markdown(&json!(combined))?.to_owned()
    } else {
        prev_markdown.clone()
    };
    let now = now_ms();
    let mut linked_prevs = Vec::new();
    let (next_doc, _) = if prev_title != next_title || prev_markdown != next_markdown {
        apply_doc_revision(
            store,
            doc,
            &next_title,
            &next_markdown,
            "ai",
            now,
            Some(allowed_linked),
            &mut linked_prevs,
        )?
    } else {
        (doc, false)
    };
    let undo = NoteUndoPayload::Updated {
        id: id.to_owned(),
        prev_title,
        prev_markdown,
        prev_by,
        linked_prevs,
    };
    Ok((
        json!({
            "id": id,
            "title": next_doc["title"],
            "updatedAt": next_doc["updatedAt"],
            "link": format!("epoch://docs/{id}"),
        }),
        undo,
    ))
}

pub(crate) fn ai_move(
    store: &Store,
    id: &str,
    folder: Option<&str>,
    suggest_folder: Option<&str>,
) -> io::Result<(Value, NoteUndoPayload)> {
    recover(store)?;
    let mut doc = ai_get(store, id)?;
    let prev_folder_id = doc["folderId"].clone();
    let prev_suggestion = doc["folderSuggestion"].clone();
    let tree = load_folders_tree(store)?;
    let folders = tree["folders"]
        .as_array()
        .ok_or_else(|| invalid("Invalid folder list"))?;
    let (folder_id, suggestion) = ai_placement(store, folder, suggest_folder)?;
    check_folder(folders, &folder_id, &Value::Null)?;
    placement(&mut doc, "folderId", &folder_id, &Value::Null);
    if let Some(ref s) = suggestion {
        doc["folderSuggestion"] = json!(s);
    } else if let Some(obj) = doc.as_object_mut() {
        obj.remove("folderSuggestion");
    }
    save(store, &doc)?;
    let mut out = json!({
        "id": id,
        "folderId": doc["folderId"],
    });
    if let Some(s) = suggestion {
        out["suggest_folder"] = json!(s);
        out["approval"] = json!("Owner approval required in Notes");
    }
    Ok((
        out,
        NoteUndoPayload::Moved {
            id: id.to_owned(),
            prev_folder_id,
            prev_suggestion,
        },
    ))
}

pub(crate) fn ai_undo(store: &Store, undo: &NoteUndoPayload, locked_ids: &HashSet<String>) -> io::Result<()> {
    recover(store)?;
    let now = now_ms();
    match undo {
        NoteUndoPayload::Created { id } => {
            if locked_ids.contains(id) {
                return Err(invalid("Note is currently being edited"));
            }
            if let Ok(mut doc) = ai_get(store, id) {
                if doc["by"] != "ai" {
                    return Err(invalid(
                        "This note changed after Chat made it. Delete it from Notes instead.",
                    ));
                }
                doc["deletedAt"] = json!(now);
                save(store, &doc)?;
            }
            Ok(())
        }
        NoteUndoPayload::Updated {
            id,
            prev_title,
            prev_markdown,
            prev_by,
            linked_prevs,
        } => {
            if locked_ids.contains(id) || linked_prevs.iter().any(|(lid, _, _, _)| locked_ids.contains(lid)) {
                return Err(invalid("Note is currently being edited"));
            }
            let mut doc = ai_get(store, id)?;
            if doc["title"] == prev_title.as_str() && doc["markdown"] == prev_markdown.as_str() {
                return Ok(());
            }
            // Never undo over the owner's later edits; the note's history still has Chat's version.
            if doc["by"] != "ai" {
                return Err(invalid(
                    "This note changed after Chat edited it. Use its history in Notes instead.",
                ));
            }
            revise(&mut doc, prev_title, prev_markdown, now);
            doc["by"] = json!(prev_by);
            let mut records = Vec::new();
            for (lid, ltitle, lmd, lby) in linked_prevs {
                if let Ok(mut ldoc) = ai_get(store, lid)
                    && ldoc["by"] == "ai"
                {
                    revise(&mut ldoc, ltitle, lmd, now);
                    ldoc["by"] = json!(lby);
                    records.push(ldoc);
                }
            }
            if records.is_empty() {
                save(store, &doc)?;
            } else {
                records.push(doc);
                commit_changes(store, &json!({"records": records, "drawings": []}))?;
            }
            Ok(())
        }
        NoteUndoPayload::Moved {
            id,
            prev_folder_id,
            prev_suggestion,
        } => {
            if locked_ids.contains(id) {
                return Err(invalid("Note is currently being edited"));
            }
            let mut doc = ai_get(store, id)?;
            let tree = load_folders_tree(store)?;
            let folders = tree["folders"]
                .as_array()
                .ok_or_else(|| invalid("Invalid folder list"))?;
            let target_folder = if check_folder(folders, prev_folder_id, &Value::Null).is_ok() {
                prev_folder_id.clone()
            } else {
                Value::Null
            };
            placement(&mut doc, "folderId", &target_folder, &Value::Null);
            if prev_suggestion.is_string() {
                doc["folderSuggestion"] = prev_suggestion.clone();
            } else if let Some(obj) = doc.as_object_mut() {
                obj.remove("folderSuggestion");
            }
            save(store, &doc)?;
            Ok(())
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn protected_markdown_offsets() {
        let text = "> - ````\n>   [[Target]]\n>   ```\n>   [[Target]]\n>   ````\n`multi\n[[Target]]`\n    [[Target]]\n[label]: [[Target]]\n[[Target]]";
        let found = tokens(text);
        assert_eq!(found.len(), 1);
        assert_eq!(found[0].2.start, text.rfind("[[Target]]").unwrap());
    }

    #[test]
    fn pins_tags_and_rename_backlinks() {
        let scratch = std::env::temp_dir().join(format!("epoch-links-{}", std::process::id()));
        let store = Store::new(&scratch);
        let run = |method, data| call(&store, method, &data).unwrap();
        let target = run("create", json!({"title":"Target","markdown":""}))["doc"].clone();
        let source = run(
            "create",
            json!({"title":"Source","markdown":"[[TARGET]] #One #one `[[Target]] #ignored`"}),
        )["doc"]
            .clone();
        assert_eq!(
            run("pin", json!({"id":source["id"],"pinned":true}))["doc"]["pinned"],
            true
        );
        let listing = run("list", json!({"query":"#one"}));
        assert_eq!(listing["docs"][0]["pinned"], true);
        assert_eq!(listing["docs"].as_array().unwrap().len(), 1);
        assert_eq!(run("tags", json!({}))["tags"], json!([{"tag":"one","count":1}]));
        assert_eq!(
            run("linked-from", json!({"id":target["id"]}))["docs"][0]["id"],
            source["id"]
        );

        let target_file = path(&target["id"]).unwrap();
        let backup = store.resolve(&format!("{target_file}.bak.1")).unwrap();
        std::os::unix::fs::symlink("unavailable", &backup).unwrap();
        assert!(
            call(
                &store,
                "update",
                &json!({"id":target["id"],"expected":target["updatedAt"],"title":"Renamed"})
            )
            .is_err()
        );
        assert_eq!(store.read_json(&target_file).unwrap().unwrap()["title"], "Target");
        assert_eq!(
            store.read_json(&path(&source["id"]).unwrap()).unwrap().unwrap()["markdown"],
            "[[Renamed]] #One #one `[[Target]] #ignored`"
        );
        assert!(store.resolve(CHANGES).unwrap().exists());
        std::fs::remove_file(&backup).unwrap();
        assert_eq!(
            run("get", json!({"id":source["id"]}))["doc"]["markdown"],
            "[[Renamed]] #One #one `[[Target]] #ignored`"
        );
        assert_eq!(run("get", json!({"id":target["id"]}))["doc"]["title"], "Renamed");
        assert_eq!(
            run("linked-from", json!({"id":target["id"]}))["docs"][0]["id"],
            source["id"]
        );
        assert!(!store.resolve(CHANGES).unwrap().exists());
        std::fs::remove_dir_all(scratch).unwrap();
    }

    #[test]
    fn trash_templates_and_markdown_output() {
        let scratch = std::env::temp_dir().join(format!("epoch-trash-{}", std::process::id()));
        let store = Store::new(&scratch);
        let run = |method, data| call(&store, method, &data).unwrap();
        let image = "0123456789abcdef0123456789abcdef.png";
        let shared = "0123456789abcdef0123456789abcdee.png";
        let text = format!(
            "{{{{date}}}} {{{{time}}}}\n![](epoch-asset:{image})\n![](dot-asset:{shared}) epoch-asset:{image}Extra"
        );
        let doc = run("create", json!({"title":"Report","markdown":text}))["doc"].clone();
        let other = run(
            "create",
            json!({"title":"Other","markdown":format!("dot-asset:{shared}に")}),
        )["doc"]
            .clone();
        let template = run("template-save", json!({"id":doc["id"]}))["template"].clone();
        let filled = run("template-create", json!({"id":template["id"]}))["doc"].clone();
        assert!(!filled["markdown"].as_str().unwrap().contains("{{"));
        assert_eq!(run("templates", json!({}))["templates"].as_array().unwrap().len(), 3);
        run("template-rename", json!({"id":template["id"],"title":"Weekly"}));
        run("template-delete", json!({"id":template["id"],"confirmed":true}));
        for asset in [image, shared] {
            store
                .write_bytes_no_backup(&format!("docs/assets/{asset}"), b"image")
                .unwrap();
        }

        for suffix in 0..2 {
            run(
                "export",
                json!({"format":"markdown","title":"..CON.txt","markdown":"report","folder":true,"destination":scratch}),
            );
            assert_eq!(
                std::fs::read_to_string(scratch.join(format!("_CON.txt-{suffix}/_CON.txt.md"))).unwrap(),
                "report"
            );
        }
        let single = scratch.join("export.md");
        std::fs::write(&single, "old content").unwrap();
        run(
            "export",
            json!({"format":"markdown","title":"Report","markdown":text,"destination":single}),
        );
        assert_eq!(std::fs::read_to_string(single).unwrap(), text);
        run(
            "export",
            json!({"format":"markdown","title":"Report","markdown":text,"folder":true,"destination":scratch}),
        );
        assert!(
            std::fs::read_to_string(scratch.join("Report-0/Report.md"))
                .unwrap()
                .contains(&format!("assets/{image}"))
        );
        assert!(
            std::fs::read_to_string(scratch.join("Report-0/Report.md"))
                .unwrap()
                .contains(&format!("assets/{shared}"))
        );
        assert!(
            std::fs::read_to_string(scratch.join("Report-0/Report.md"))
                .unwrap()
                .contains(&format!("epoch-asset:{image}Extra"))
        );
        assert!(
            run("image-read", json!({"reference":format!("epoch-asset:{image}")}))["url"].is_string()
                && run("image-read", json!({"reference":format!("dot-asset:{shared}")}))["url"].is_string()
        );
        assert_eq!(
            std::fs::read(scratch.join("Report-0/assets").join(image)).unwrap(),
            b"image"
        );

        run("delete", json!({"id":doc["id"],"expected":doc["updatedAt"]}));
        assert_eq!(run("trash", json!({}))["docs"][0]["id"], doc["id"]);
        assert!(call(&store, "hard-delete", &json!({"id":doc["id"]})).is_err());
        let mut orphan = store.read_json(&path(&doc["id"]).unwrap()).unwrap().unwrap();
        orphan["folderId"] = json!("1234567890abcdef");
        save(&store, &orphan).unwrap();
        assert_eq!(
            run("trash-restore", json!({"id":doc["id"]}))["doc"]["folderId"],
            Value::Null
        );
        assert_eq!(run("trash", json!({}))["docs"], json!([]));
        run("delete", json!({"id":doc["id"],"expected":doc["updatedAt"]}));
        run("hard-delete", json!({"id":doc["id"],"confirmed":true}));
        let primary = path(&doc["id"]).unwrap();
        assert!(!store.resolve(&primary).unwrap().exists());
        assert!(!store.resolve(&format!("{primary}.bak.1")).unwrap().exists());
        assert!(store.resolve(&format!("docs/assets/{image}")).unwrap().exists());
        let mut expired = filled;
        expired["deletedAt"] = json!(1);
        save(&store, &expired).unwrap();
        assert_eq!(run("trash", json!({}))["docs"], json!([]));
        assert!(!store.resolve(&format!("docs/assets/{image}")).unwrap().exists());
        assert!(store.resolve(&format!("docs/assets/{shared}")).unwrap().exists());
        run("delete", json!({"id":other["id"],"expected":other["updatedAt"]}));
        run("empty-trash", json!({"confirmed":true}));
        assert!(!store.resolve(&format!("docs/assets/{shared}")).unwrap().exists());
        std::fs::remove_dir_all(scratch).unwrap();
    }

    #[test]
    fn notes_round_trip_and_conflicts() {
        let path = std::env::temp_dir().join(format!("epoch-notes-{}", std::process::id()));
        std::fs::create_dir(&path).unwrap();
        let store = Store::new(&path);
        let run = |method, data| call(&store, method, &data).unwrap();
        let folder = run("folder-create", json!({"name":"Work"}))["folder"]["id"].clone();
        let child = run("folder-create", json!({"name":"Drafts", "parentId":folder}))["folder"]["id"].clone();
        assert_eq!(
            run("folder-update", json!({"id":child,"name":"Archive","parentId":null}))["folder"]["name"],
            "Archive"
        );
        let created = run("create", json!({"title":"Untitled","markdown":"","folderId":folder}));
        let id = &created["doc"]["id"];
        let expected = &created["doc"]["updatedAt"];
        let updated = run(
            "update",
            json!({"id":id,"expected":expected,"title":"Project","markdown":"# Design"}),
        );
        let conflict = run("update", json!({"id":id,"expected":expected,"markdown":"stale"}));
        assert_eq!(conflict["error"], "conflict");
        let reopened = Store::new(&path);
        let loaded = call(&reopened, "get", &json!({"id":id})).unwrap();
        assert_eq!(loaded["doc"]["markdown"], "# Design");
        assert_eq!(loaded["doc"]["revisions"][0]["title"], "Untitled");
        assert_eq!(
            run(
                "restore",
                json!({"id":id,"index":0,"expected":updated["doc"]["updatedAt"]})
            )["doc"]["markdown"],
            ""
        );
        assert_eq!(
            run("preferences", json!({"sort":"manual"}))["preferences"]["sort"],
            "manual"
        );
        assert_eq!(run("move", json!({"id":id,"folderId":child}))["doc"]["folderId"], child);
        run("reorder", json!({"kind":"doc","ids":[id],"parentId":child}));
        assert_eq!(run("get", json!({"id":id}))["doc"]["order"], 0);
        let blocked_backup = path.join("docs/folders.json.bak.3");
        std::fs::remove_file(&blocked_backup).unwrap();
        std::fs::create_dir(&blocked_backup).unwrap();
        assert!(call(&store, "folder-delete", &json!({"id":child})).is_err());
        assert!(store.read_json(PENDING).unwrap().is_some());
        std::fs::remove_dir(&blocked_backup).unwrap();
        let recovered_tree = call(&Store::new(&path), "workspace", &json!({})).unwrap();
        assert!(
            !recovered_tree["folders"]
                .as_array()
                .unwrap()
                .iter()
                .any(|f| f["id"] == child)
        );
        assert!(run("get", json!({"id":id}))["doc"]["folderId"].is_null());
        let batch = json!({"docs":[{"id":id,"folderId":folder,"order":42,"placementVersion":8}]});
        store.write_json(PENDING, &batch).unwrap();
        let recovered = call(&Store::new(&path), "get", &json!({"id":id})).unwrap();
        assert_eq!(recovered["doc"]["order"], 42);
        assert_eq!(recovered["doc"]["folderId"], folder);
        assert!(store.read_json(PENDING).unwrap().is_none());
        assert_eq!(run("delete", json!({"id":id,"expected":expected}))["error"], "conflict");
        run("delete", json!({"id":id,"expected":recovered["doc"]["updatedAt"]}));
        assert_eq!(
            run("update", json!({"id":id,"expected":expected,"markdown":"local"}))["error"],
            "missing"
        );
        assert_eq!(run("list", json!(null))["docs"], json!([]));
        for unsafe_name in ["", "..", "/", "/tmp/other", "a/b", "a\\b"] {
            assert!(call(&store, "create", &json!({"title":unsafe_name,"markdown":""})).is_err());
            assert!(call(&store, "folder-create", &json!({"name":unsafe_name})).is_err());
            assert!(call(&store, "get", &json!({"id":unsafe_name})).is_err());
        }
        std::fs::write(path.join("docs/folders.json"), b"{").unwrap();
        assert!(call(&store, "folder-create", &json!({"name":"Other"})).is_err());
        assert_eq!(std::fs::read(path.join("docs/folders.json")).unwrap(), b"{");
        std::fs::remove_dir_all(path).unwrap();
    }

    #[test]
    fn drawing_note_bundle_export_expands_preview_and_rejects_symlinks() {
        let dir = std::env::temp_dir().join(format!("epoch-notes-draw-export-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir(&dir).unwrap();
        let store = Store::new(&dir);
        let draw_id = "1122334455667788";
        let asset = "0123456789abcdef0123456789abcdef.png";
        store
            .write_bytes_no_backup(&format!("docs/assets/{asset}"), b"pngbytes")
            .unwrap();
        let drawing = json!({
            "id": draw_id,
            "createdAt": 1,
            "updatedAt": 1,
            "preview": format!("epoch-asset:{asset}"),
            "scene": {"v": 2, "paper": "white", "elements": []}
        });
        store
            .write_json(&format!("docs/drawings/{draw_id}.json"), &drawing)
            .unwrap();

        call(
            &store,
            "export",
            &json!({
                "format": "markdown",
                "title": "Diagram Note",
                "markdown": format!("![](epoch-draw:{draw_id})\n![](dot-draw:{draw_id})\n![](epoch-draw:0000000000000000)"),
                "folder": true,
                "destination": dir
            }),
        )
        .unwrap();
        let exported = std::fs::read_to_string(dir.join("Diagram Note-0/Diagram Note.md")).unwrap();
        assert!(exported.contains(&format!("![](assets/{asset})")));
        assert!(!exported.contains("epoch-draw:"));
        assert!(!exported.contains("dot-draw:"));
        assert_eq!(
            std::fs::read(dir.join(format!("Diagram Note-0/assets/{asset}"))).unwrap(),
            b"pngbytes"
        );

        #[cfg(unix)]
        {
            let real = dir.join("real.md");
            let link = dir.join("link.md");
            std::fs::write(&real, b"keep").unwrap();
            std::os::unix::fs::symlink(&real, &link).unwrap();
            assert!(
                call(
                    &store,
                    "export",
                    &json!({"format":"markdown","title":"Safe","markdown":"hello","destination":link})
                )
                .is_err()
            );
            assert_eq!(std::fs::read(&real).unwrap(), b"keep");
        }
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn ai_undo_rename_leaves_owner_edited_linked_note_alone() {
        let dir = std::env::temp_dir().join(format!("epoch-notes-undo-{}", uuid::Uuid::new_v4().simple()));
        std::fs::create_dir_all(&dir).unwrap();
        let store = Store::new(dir.clone());
        let note_a = call(&store, "create", &json!({"title": "Alpha", "markdown": "Body A"})).unwrap();
        let id_a = note_a["doc"]["id"].as_str().unwrap().to_owned();
        let note_b = call(&store, "create", &json!({"title": "Beta", "markdown": "See [[Alpha]]"})).unwrap();
        let id_b = note_b["doc"]["id"].as_str().unwrap().to_owned();
        let allowed: HashSet<String> = [id_b.clone()].into_iter().collect();
        let (_, undo) = ai_update(&store, &id_a, Some("Gamma"), Some("Body A"), None, &allowed).unwrap();
        let b_after_ai = ai_get(&store, &id_b).unwrap();
        assert_eq!(b_after_ai["markdown"], "See [[Gamma]]");
        assert_eq!(b_after_ai["by"], "ai");
        // Owner edits B after AI's rename.
        call(
            &store,
            "update",
            &json!({
                "id": id_b,
                "title": "Beta",
                "markdown": "See [[Gamma]] and my new edit",
                "expected": b_after_ai["updatedAt"],
            }),
        )
        .unwrap();
        ai_undo(&store, &undo, &HashSet::new()).unwrap();
        assert_eq!(ai_get(&store, &id_a).unwrap()["title"], "Alpha");
        assert_eq!(
            ai_get(&store, &id_b).unwrap()["markdown"],
            "See [[Gamma]] and my new edit"
        );
        std::fs::remove_dir_all(dir).unwrap();
    }
}
