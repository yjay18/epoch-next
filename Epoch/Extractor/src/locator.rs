/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Runs entirely in the renderer. The UI receives only the fingerprint of
//! the current selection, or the number of matches painted on a revisit.
use super::fingerprint::{self, Fingerprint, PER_PAGE};
use serde::Deserialize;
use serde_json::{Value, json};

const MAX_TEXT: usize = 512 * 1024;
const MAX_SPANS: usize = 256;

#[derive(Deserialize)]
struct Request {
    nodes: Vec<Node>,
    selection: Option<(i64, usize, i64, usize)>,
    #[serde(default)]
    marks: Vec<Mark>,
}
#[derive(Deserialize)]
struct Node {
    id: i64,
    text: String,
    space: bool,
}
#[derive(Deserialize)]
struct Mark {
    id: String,
    anchor: Fingerprint,
}

// One entry per non-whitespace run. DOM offsets count UTF-16 code units,
// while the fingerprint uses UTF-8 bytes with whitespace collapsed.
struct Run {
    byte: u32,
    slot: u32,
    offset: u32,
}
struct Text {
    flat: String,
    runs: Vec<Run>,
    begin: Option<usize>,
    end: Option<usize>,
}

impl Text {
    fn build(input: &Request) -> Option<Self> {
        if input.nodes.len() > 16384 || input.nodes.iter().map(|n| n.text.len()).sum::<usize>() > MAX_TEXT {
            return None;
        }
        let mut flat = String::new();
        let mut runs = Vec::new();
        let mut begin = None;
        let mut end = None;
        for (slot, node) in input.nodes.iter().enumerate() {
            if node.space && !flat.is_empty() && !flat.ends_with(' ') {
                flat.push(' ');
            }
            let mut offset = 0;
            let mut edge = |byte: usize, units: usize| {
                if let Some((a, start, b, finish)) = input.selection {
                    if node.id == a && units == start {
                        begin = Some(byte);
                    }
                    if node.id == b && units == finish {
                        end = Some(byte);
                    }
                }
            };
            for ch in node.text.chars() {
                edge(flat.len(), offset);
                if ch.is_whitespace() {
                    if !flat.is_empty() && !flat.ends_with(' ') {
                        flat.push(' ');
                    }
                } else {
                    if offset == 0 || flat.ends_with(' ') {
                        runs.push(Run {
                            slot: slot as u32,
                            byte: flat.len() as u32,
                            offset: offset as u32,
                        });
                    }
                    flat.push(ch);
                }
                offset += ch.len_utf16();
            }
            edge(flat.len(), offset);
        }
        Some(Self { flat, runs, begin, end })
    }

    fn grab(&self) -> Option<(Fingerprint, usize)> {
        let start = self.begin?;
        let end = self.end?;
        let text = self.flat.get(start..end)?;
        let quote = fingerprint::normalize(text)?;
        let start = start + text.len() - text.trim_start().len();
        let anchor = Fingerprint::from_parts(&self.flat[..start], &quote, &self.flat[start + quote.len()..]);
        // Decline a perfectly ambiguous selection instead of picking another
        // occurrence on the next visit.
        (self.locate(&[&anchor])[0]? == start).then_some((anchor, start))
    }

    fn locate(&self, marks: &[&Fingerprint]) -> [Option<usize>; PER_PAGE] {
        let bytes = self.flat.as_bytes();
        let mut best = [None; PER_PAGE];
        let mut scores = [0; PER_PAGE];
        let mut counts = [0; PER_PAGE];
        let mut probes = [0; PER_PAGE];
        let mut table = vec![0u32; 65536];
        // Share one linear scan across all ordinary passages. The same
        // procedure covers each distinct width shorter than eight bytes.
        for width in 1..=8 {
            let mut active = 0u32;
            for (slot, anchor) in marks.iter().enumerate() {
                if anchor.bytes.min(8) == width && anchor.valid() {
                    active |= 1 << slot;
                    table[anchor.filter as usize] |= 1 << slot;
                }
            }
            if active == 0 {
                continue;
            }
            for (i, sample) in bytes.windows(width).enumerate() {
                let mut hits = table[fingerprint::tag(sample) as usize] & active;
                while hits != 0 {
                    let slot = hits.trailing_zeros() as usize;
                    hits &= hits - 1;
                    let anchor = marks[slot];
                    let Some(candidate) = self.flat.get(i..i + anchor.bytes) else {
                        continue;
                    };
                    // Bound work even if a long document repeats the prefix
                    // at every byte. Never use a partial search to paint.
                    probes[slot] += 1;
                    if probes[slot] > 4096 {
                        active &= !(1 << slot);
                        best[slot] = None;
                        continue;
                    }
                    if !anchor.matches(candidate) {
                        continue;
                    }
                    counts[slot] += 1;
                    if counts[slot] > 64 {
                        active &= !(1 << slot);
                        best[slot] = None;
                        continue;
                    }
                    let around = fingerprint::context(&self.flat[..i], &self.flat[i + anchor.bytes..]);
                    let score = 1 + around.into_iter().zip(anchor.context).filter(|(a, b)| a == b).count();
                    if score > scores[slot] {
                        best[slot] = Some(i);
                        scores[slot] = score;
                    } else if score == scores[slot] {
                        best[slot] = None;
                    }
                }
                if active == 0 {
                    break;
                }
            }
        }
        best
    }

    fn position(&self, byte: usize, at_end: bool) -> Option<(usize, usize)> {
        let index = self
            .runs
            .partition_point(|r| (r.byte as usize) < byte + usize::from(!at_end));
        let run = self.runs.get(index.checked_sub(1)?)?;
        let tail = self.flat.get(run.byte as usize..byte)?;
        Some((run.slot as usize, run.offset as usize + tail.encode_utf16().count()))
    }

    fn spans(&self, nodes: &[Node], anchor: &Fingerprint, byte: usize) -> Option<Vec<(i64, usize, usize)>> {
        let (first, start) = self.position(byte, false)?;
        let (last, end) = self.position(byte + anchor.bytes, true)?;
        if last.checked_sub(first)? >= 64 {
            return None;
        }
        let mut spans = Vec::new();
        for (i, node) in nodes.iter().enumerate().take(last + 1).skip(first) {
            let from = if i == first { start } else { 0 };
            let to = if i == last {
                end
            } else {
                node.text.encode_utf16().count()
            };
            if from < to {
                spans.push((node.id, from, to));
            }
        }
        Some(spans)
    }
}

pub(super) fn project(bytes: &[u8]) -> Option<Value> {
    let request: Request = serde_json::from_slice(bytes).ok()?;
    let text = Text::build(&request)?;
    if request.selection.is_some() {
        let (anchor, byte) = text.grab()?;
        text.spans(&request.nodes, &anchor, byte)?;
        return Some(json!({"anchor":anchor}));
    }
    if request.marks.len() > PER_PAGE {
        return None;
    }
    let mut matched = Vec::new();
    let mut total = 0;
    let positions = text.locate(&request.marks.iter().map(|m| &m.anchor).collect::<Vec<_>>());
    for (mark, position) in request.marks.into_iter().zip(positions) {
        if mark.id.len() != 32 || !mark.id.bytes().all(|b| b.is_ascii_hexdigit()) {
            return None;
        }
        if let Some(byte) = position
            && let Some(spans) = text.spans(&request.nodes, &mark.anchor, byte)
        {
            total += spans.len();
            if total <= MAX_SPANS && !spans.is_empty() {
                matched.push(json!({"id":mark.id,"spans":spans}));
            }
        }
    }
    Some(json!({"matched":matched}))
}
