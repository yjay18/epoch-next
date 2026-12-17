/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{page_context::display_text, storage};
use std::io;
use std::path::Path;

pub(super) const MAX_TIME: i64 = 8_640_000_000;
pub(super) const MAX_SHIFT: i64 = 15_000;

#[derive(Clone, Debug)]
pub(super) struct Cue {
    pub start: i64,
    pub end: i64,
    pub text: String,
}

pub(super) fn clock(position: i64) -> String {
    let seconds = position.max(0) / 1000;
    let (minutes, seconds) = (seconds / 60, seconds % 60);
    if minutes < 60 {
        format!("{minutes}:{seconds:02}")
    } else {
        format!("{}:{:02}:{seconds:02}", minutes / 60, minutes % 60)
    }
}

// Qt gets plain text, never WebVTT markup, instructions or rich text.
// Remove actual tags before decoding entities so a literal comparison survives.
pub(super) fn plain(input: &str) -> String {
    let mut out = String::new();
    let mut remaining = input;
    while let Some((before, after)) = remaining.split_once('<') {
        out.push_str(before);
        let Some((tag, tail)) = after.split_once('>') else {
            out.push('<');
            remaining = after;
            break;
        };
        let name = tag.trim_start_matches('/').split([' ', '.']).next().unwrap_or("");
        if matches!(
            name,
            "i" | "b" | "u" | "v" | "lang" | "c" | "ruby" | "rt" | "font" | "strong" | "em"
        ) || (name.as_bytes().first().is_some_and(u8::is_ascii_digit) && name.contains(':'))
        {
            remaining = tail;
        } else if matches!(name, "br" | "br/") {
            out.push(' ');
            remaining = tail;
        } else {
            out.push('<');
            out.push_str(tag);
            out.push('>');
            remaining = tail;
        }
    }
    out.push_str(remaining);
    if out.contains('&') {
        for (entity, value) in [
            ("&lt;", "<"),
            ("&gt;", ">"),
            ("&nbsp;", " "),
            ("&lrm;", ""),
            ("&rlm;", ""),
            ("&quot;", "\""),
            ("&#39;", "'"),
            ("&amp;", "&"),
        ] {
            out = out.replace(entity, value);
        }
    }
    display_text(&out, 480)
}

pub(super) fn lines(cues: &[Cue]) -> String {
    let mut lines: Vec<&str> = vec![];
    for cue in cues {
        let text = cue.text.as_str();
        if text.is_empty() || lines.iter().any(|other| other.ends_with(text)) {
            continue;
        }
        // Rolling captions commonly replace a partial line while it is still active.
        lines.retain(|other| !text.starts_with(*other));
        lines.push(text);
    }
    lines.join("\n")
}

fn invalid() -> io::Error {
    io::Error::other("Choose a UTF-8 WebVTT or SRT file up to 2 MB with valid timing")
}

fn number(text: &str, digits: std::ops::RangeInclusive<usize>) -> Option<i64> {
    if !digits.contains(&text.len()) || !text.bytes().all(|n| n.is_ascii_digit()) {
        return None;
    }
    text.parse().ok()
}

fn time(input: &str) -> Option<i64> {
    let (whole, ms) = input.split_once(['.', ','])?;
    let ms = number(ms, 3..=3)?;
    let mut parts = whole.rsplit(':');
    let seconds = number(parts.next()?, 2..=2)?;
    let minutes = number(parts.next()?, 2..=2)?;
    let hours = if let Some(h) = parts.next() {
        number(h, 1..=4)?
    } else {
        0
    };
    let position = ((hours * 60 + minutes) * 60 + seconds) * 1000 + ms;
    (minutes < 60 && seconds < 60 && parts.next().is_none() && position <= MAX_TIME).then_some(position)
}

pub(super) struct File {
    pub cues: Vec<Cue>,
}

impl File {
    pub fn read(path: &Path) -> io::Result<Self> {
        let kind = path
            .extension()
            .and_then(|part| part.to_str())
            .unwrap_or_default()
            .to_ascii_lowercase();
        if !path.is_absolute() || !matches!(kind.as_str(), "vtt" | "srt") {
            return Err(invalid());
        }
        let bytes = storage::read_file(path, 2 * 1024 * 1024)
            .ok()
            .flatten()
            .ok_or_else(invalid)?;
        let text = std::str::from_utf8(&bytes).map_err(|_| invalid())?;
        Self::parse(text, kind == "vtt")
    }

    pub fn parse(text: &str, webvtt: bool) -> io::Result<Self> {
        if text.contains('\0') {
            return Err(invalid());
        }
        let body = text
            .trim_start_matches('\u{feff}')
            .replace("\r\n", "\n")
            .replace('\r', "\n");
        let mut blocks = body.trim().split("\n\n").map(str::trim).filter(|s| !s.is_empty());
        if webvtt {
            let header = blocks.next().ok_or_else(invalid)?;
            if header.split_whitespace().next() != Some("WEBVTT") || header.contains("-->") {
                return Err(invalid());
            }
        }
        let mut cues = Vec::new();
        for block in blocks {
            let mut rows = block.lines();
            let first = rows.next().ok_or_else(invalid)?;
            if webvtt && matches!(first.split_whitespace().next(), Some("NOTE" | "STYLE" | "REGION")) {
                continue;
            }
            if block.len() > 16 * 1024 || cues.len() >= 25_000 {
                return Err(invalid());
            }
            let times = if first.contains("-->") {
                first
            } else {
                rows.next().ok_or_else(invalid)?
            };
            let (start, end) = times.split_once("-->").ok_or_else(invalid)?;
            let start = time(start.trim()).ok_or_else(invalid)?;
            let end = time(end.split_whitespace().next().ok_or_else(invalid)?)
                .filter(|end| *end > start)
                .ok_or_else(invalid)?;
            let text = rows.collect::<Vec<_>>().join("\n");
            if text.contains("-->") {
                return Err(invalid());
            }
            let text = plain(&text);
            if !text.is_empty() {
                cues.push(Cue { start, end, text });
            }
        }
        if cues.is_empty() {
            return Err(invalid());
        }
        cues.sort_by_key(|cue| (cue.start, -cue.end));
        Ok(Self { cues })
    }

    pub fn at(&self, position: i64) -> (Vec<Cue>, Option<i64>) {
        let middle = self.cues.partition_point(|cue| cue.start <= position);
        let mut next = self.cues.get(middle).map(|cue| cue.start);
        let mut cues = Vec::new();
        for cue in self.cues[..middle]
            .iter()
            .rev()
            .take(64)
            .filter(|cue| cue.end > position)
            .take(4)
        {
            next = Some(next.map_or(cue.end, |n| n.min(cue.end)));
            cues.push(cue.clone());
        }
        cues.reverse();
        (cues, next)
    }
}
