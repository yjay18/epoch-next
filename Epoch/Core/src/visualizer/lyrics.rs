/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local, timed LRC text. Position comes from the chosen tab's media session.
//! A seek does a binary search. Neither wall time nor the drawing loop advances
//! the lyrics. Emit only when a line or an enhanced word boundary changes.

use serde_json::{Value, json};
use std::io;

const MAX_TIME: i64 = 24 * 60 * 60 * 1000;
const MAX_OFFSET: i64 = 60_000;

fn invalid() -> io::Error {
    io::Error::other("Paste timed LRC text with lines like [00:12.50] Your words")
}
fn too_long() -> io::Error {
    io::Error::other("Use up to 64 KiB, 1,500 cues and 480 characters per line")
}

fn decimal(s: &str) -> Option<i64> {
    if s.is_empty() || !s.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    s.parse().ok()
}
fn timestamp(s: &str) -> Option<i64> {
    let (minutes, rest) = s.split_once(':')?;
    if minutes.len() > 4 {
        return None;
    }
    let minutes = decimal(minutes)?;
    let (seconds, fraction) = rest.split_once(['.', ':']).unwrap_or((rest, ""));
    let seconds = decimal(seconds)?;
    if seconds >= 60 || fraction.len() > 3 {
        return None;
    }
    let frac = if fraction.is_empty() {
        0
    } else {
        decimal(fraction)? * 10i64.pow(3 - fraction.len() as u32)
    };
    let ms = (minutes * 60 + seconds) * 1000 + frac;
    (ms <= MAX_TIME).then_some(ms)
}

#[derive(Clone, Debug)]
struct Line {
    at: i64,
    text: String,
    // start time and UTF-8 byte offset of each word
    words: Vec<(i64, usize)>,
}

impl Line {
    fn new(at: i64, text: &str) -> io::Result<Self> {
        let mut line = Line {
            at,
            text: String::new(),
            words: Vec::new(),
        };
        let mut rest = text;
        while let Some((before, after)) = rest.split_once('<') {
            line.text.push_str(before);
            rest = after;
            if let Some((raw, tail)) = after.split_once('>')
                && let Some(ms) = timestamp(raw)
                && ms >= at
                && line.words.last().is_none_or(|(last, _)| ms >= *last)
            {
                if line.words.len() >= 160 {
                    return Err(too_long());
                }
                line.words.push((ms, line.text.len()));
                rest = tail;
            } else {
                line.text.push('<');
            }
        }
        line.text.push_str(rest);
        if line.text.chars().count() > 480 {
            return Err(too_long());
        }
        Ok(line)
    }
}

#[derive(Debug)]
pub(super) struct Lyrics {
    lines: Vec<Line>,
    offset: i64,
    adjustment: i64,
    last: Option<(usize, usize)>,
}

impl Lyrics {
    pub(super) fn parse(text: &str) -> io::Result<Self> {
        if text.len() > 65536 {
            return Err(too_long());
        }
        let mut lines = Vec::new();
        let mut offset = 0;
        let mut text_bytes = 0;
        for raw in text.trim_start_matches('\u{feff}').lines() {
            let mut s = raw.trim();
            if let Some(value) = s.strip_prefix("[offset:").and_then(|v| v.strip_suffix(']')) {
                offset = value
                    .trim()
                    .parse::<i64>()
                    .ok()
                    .filter(|v| (-MAX_OFFSET..=MAX_OFFSET).contains(v))
                    .ok_or_else(invalid)?;
                continue;
            }
            let mut times = Vec::new();
            while let Some((time, rest)) = s.strip_prefix('[').and_then(|t| t.split_once(']')) {
                let Some(t) = timestamp(time) else { break };
                if times.len() == 16 {
                    return Err(too_long());
                }
                times.push(t);
                s = rest.trim_start();
            }
            if times.is_empty() {
                continue;
            }
            // Limit the work before parsing optional inline word timestamps.
            if s.len() > 4896 {
                return Err(too_long());
            }
            let line = Line::new(times[0], s)?;
            for ms in times {
                text_bytes += line.text.len();
                if lines.len() >= 1500 || text_bytes > 128 * 1024 {
                    return Err(too_long());
                }
                let mut other = line.clone();
                other.at = ms;
                for (word, _) in &mut other.words {
                    *word += ms - line.at;
                }
                lines.push(other);
            }
        }
        if !lines.iter().any(|l| !l.text.is_empty()) {
            return Err(invalid());
        }
        lines.sort_by_key(|l| l.at);
        Ok(Self {
            lines,
            offset,
            adjustment: 0,
            last: None,
        })
    }

    pub(super) fn info(&self) -> Value {
        json!({"ok":true,"count":self.lines.len(),"shift":self.adjustment})
    }
    pub(super) fn adjust(&mut self, step: i64) -> io::Result<Value> {
        if !matches!(step, -250 | 0 | 250) {
            return Err(invalid());
        }
        self.adjustment = if step == 0 {
            0
        } else {
            (self.adjustment + step).clamp(-10_000, 10_000)
        };
        self.last = None;
        Ok(self.info())
    }

    pub(super) fn at(&mut self, ms: Option<i64>) -> Option<Value> {
        let Some(position) = ms.filter(|v| (0..=MAX_TIME).contains(v)) else {
            return self.last.take().map(|_| Value::Null);
        };
        // Positive file offsets advance lyrics. A positive UI delay holds them back.
        let now = position + self.offset - self.adjustment;
        let n = self.lines.partition_point(|line| line.at <= now);
        let current = n.checked_sub(1).map(|i| &self.lines[i]);
        let head = current.map_or(0, |line| {
            let word = line.words.partition_point(|(at, _)| *at <= now);
            line.words.get(word).map_or(line.text.len(), |(_, i)| *i)
        });
        if self.last == Some((n, head)) {
            return None;
        }
        self.last = Some((n, head));
        let next = self.lines.get(n).map_or("", |line| line.text.as_str());
        let (sung, remaining) = current.map_or(("", ""), |line| line.text.split_at(head));
        Some(json!({"sung":sung,"remaining":remaining,"next":next}))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn word_and_line_timing_follows_backward_seeks_and_missing_clocks() {
        let mut l=Lyrics::parse("\u{feff}[ar:Example]\r\n[00:04.25]Shore\n[00:01.0][00:12.00]<00:01.000>Blue <00:02.30>🌊 tides\n[00:08.02]\n[offset:+250]").unwrap();
        assert_eq!(l.info()["count"], 4);
        assert_eq!(l.at(Some(0)).unwrap()["next"], "Blue 🌊 tides");
        let first = l.at(Some(750)).unwrap();
        assert_eq!(first["sung"], "Blue ");
        assert_eq!(first["remaining"], "🌊 tides");
        assert!(l.at(Some(751)).is_none());
        assert_eq!(l.at(Some(2050)).unwrap()["sung"], "Blue 🌊 tides");
        assert_eq!(l.at(Some(4000)).unwrap()["sung"], "Shore");
        assert_eq!(l.at(Some(8200)).unwrap()["sung"], "");
        assert_eq!(l.at(Some(12200)).unwrap()["sung"], "Blue ");
        assert_eq!(l.at(Some(4400)).unwrap()["sung"], "Shore");
        assert_eq!(l.at(None), Some(Value::Null));
        assert_eq!(l.at(None), None);
        assert_eq!(l.at(Some(4400)).unwrap()["sung"], "Shore");
        assert!(l.adjust(200).is_err());
        assert_eq!(l.adjust(250).unwrap()["shift"], 250);
        assert_eq!(l.at(Some(4000)).unwrap()["sung"], "Blue 🌊 tides");
        assert_eq!(l.adjust(0).unwrap()["shift"], 0);
        assert_eq!(l.at(Some(4000)).unwrap()["sung"], "Shore");
    }
    #[test]
    fn parser_checks_expansion_time_and_text_limits_and_preserves_literal_markup() {
        for t in [
            "",
            "Untimed",
            "[ar:artist]",
            "[00:60.00]test",
            "[0:01.9999]oops",
            "[99999:00]oops",
            "[00:00]\n[offset:-999999]",
            "[1:12]",
        ] {
            assert!(Lyrics::parse(t).is_err(), "{t}");
        }
        for t in [
            "[00:00]line\n".repeat(1501),
            format!("[00:00]{}", "a".repeat(481)),
            format!("{}Hi", "[01:10]".repeat(17)),
            "a".repeat(65537),
        ] {
            assert!(Lyrics::parse(&t).is_err());
        }
        let mut l = Lyrics::parse("[00:00.01]<b>Not HTML</b>\n[00:00.902]End").unwrap();
        assert_eq!(l.at(Some(10)).unwrap()["sung"], "<b>Not HTML</b>");
        assert_eq!(l.at(Some(902)).unwrap()["sung"], "End");
    }
}
