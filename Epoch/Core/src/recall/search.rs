/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local lexical retrieval. A sorted list of compact word counts per record
//! keeps a keystroke from reopening or tokenizing every saved page.

use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet, hash_map::DefaultHasher};
use std::hash::{Hash, Hasher};

#[derive(Clone, Copy, Debug, Deserialize, Serialize, PartialEq, Eq)]
#[serde(rename_all = "lowercase")]
pub(super) enum Kind {
    Tab,
    Page,
    History,
    Reading,
    Note,
    Chat,
    Space,
    Drawing,
}

#[derive(Serialize, Deserialize)]
pub(super) struct Document {
    pub kind: Kind,
    pub id: String,
    #[serde(default)]
    pub url: String,
    pub title: String,
    #[serde(default)]
    pub text: String,
    #[serde(default)]
    pub at: u64,
}

pub(super) struct Indexed {
    pub doc: Document,
    // Sorting the hashes makes lookup independent of the body size. We
    // verify the actual words again when preparing a displayed excerpt.
    words: Vec<u64>,
    count: usize,
}

fn hash(term: &str) -> u64 {
    let mut h = DefaultHasher::new();
    term.hash(&mut h);
    h.finish()
}

pub(super) fn clean(raw: &str, limit: usize) -> String {
    let mut result = String::new();
    let mut space = false;
    for ch in raw.chars().take(limit.saturating_mul(4)) {
        if ch.is_whitespace() {
            space = !result.is_empty();
            continue;
        }
        if ch.is_control() || matches!(ch,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}') {
            continue;
        }
        if result.len() + ch.len_utf8() + usize::from(space) > limit {
            break;
        }
        if space {
            result.push(' ');
            space = false;
        }
        result.push(ch);
    }
    result
}

fn words(input: &str) -> impl Iterator<Item = &str> {
    input
        .split(|c: char| !c.is_alphanumeric())
        .filter(|s| s.len() >= 2 && s.len() <= 128)
}

impl Indexed {
    pub fn new(mut doc: Document) -> Self {
        doc.title = clean(&doc.title, 768);
        doc.text = clean(&doc.text, 16_000);
        let mut counts = vec![];
        let title = doc.title.to_lowercase();
        let body = doc.text.to_lowercase();
        for word in words(&title) {
            let code = hash(word);
            counts.extend([code, code]);
        }
        counts.extend(words(&body).take(4500).map(hash));
        let count = counts.len();
        // Pack a saturated frequency in the low byte.
        for term in &mut counts {
            *term &= !255;
        }
        counts.sort_unstable();
        let mut n = 0;
        for i in 0..counts.len() {
            let code = counts[i];
            if n > 0 && counts[n - 1] & !255 == code {
                if counts[n - 1] & 255 < 255 {
                    counts[n - 1] += 1;
                }
            } else {
                counts[n] = code + 1;
                n += 1;
            }
        }
        counts.truncate(n);
        counts.shrink_to_fit();
        Self {
            doc,
            words: counts,
            count,
        }
    }

    fn frequency(&self, key: u64) -> u8 {
        self.words
            .binary_search_by_key(&(key & !255), |v| v & !255)
            .map_or(0, |i| self.words[i] as u8)
    }
}

fn terms(query: &str) -> Vec<String> {
    let query = clean(query, 800).to_lowercase();
    let mut text = query.as_str();
    for prefix in [
        "where did i read ",
        "what did i read ",
        "when did i read ",
        "where did i see ",
        "what did i see ",
        "when did i see ",
        "where did i look at ",
        "what did i look at ",
    ] {
        if let Some(rest) = text.strip_prefix(prefix) {
            text = rest
                .strip_prefix("about ")
                .or_else(|| rest.strip_prefix("on "))
                .unwrap_or(rest);
            break;
        }
    }
    let mut seen = HashSet::new();
    words(text)
        .filter(|&word| seen.insert(word))
        .take(12)
        .map(str::to_owned)
        .collect()
}

// The native Qt interface uses UTF-16 indices. Keep the ranges aligned even
// when lowercasing changes byte length, such as a dotted capital I.
fn hits(text: &str, query: &[String]) -> Vec<(usize, usize)> {
    let mut out = Vec::new();
    if query.is_empty() {
        return out;
    }
    for word in words(text) {
        let lower = word.to_lowercase();
        if query.contains(&lower) {
            let offset = word.as_ptr() as usize - text.as_ptr() as usize;
            out.push((offset, offset + word.len()));
            if out.len() >= 40 {
                break;
            }
        }
    }
    out
}

fn excerpt(text: &str, query: &[String], clip: bool) -> (String, Vec<(usize, usize)>) {
    let spans = hits(text, query);
    let at = spans.first().map_or(0, |r| r.0);
    let mut start = if clip {
        text.floor_char_boundary(at.saturating_sub(60))
    } else {
        0
    };
    if start > 0
        && let Some(n) = text[start..at].find(' ')
    {
        start += n + 1;
    }
    let end = if clip {
        text.floor_char_boundary((start + 250).min(text.len()))
    } else {
        text.len()
    };
    let lead = usize::from(start > 0);
    let mut display = String::new();
    if start > 0 {
        display.push('…');
    }
    display.push_str(&text[start..end]);
    if end < text.len() {
        display.push('…');
    }
    let marks = spans
        .into_iter()
        .filter(|(a, b)| *a >= start && *b <= end)
        .map(|(a, b)| {
            (
                lead + text[start..a].encode_utf16().count(),
                text[a..b].encode_utf16().count(),
            )
        })
        .collect();
    (display, marks)
}

pub(super) fn rank<'a>(
    documents: impl Iterator<Item = &'a Indexed>,
    query: &str,
    filter: Option<Kind>,
    limit: usize,
) -> Value {
    let terms = terms(query);
    let mut candidates = Vec::new();
    let mut total = 0usize;
    let mut n = 0usize;
    let keys = terms.iter().map(|t| hash(t)).collect::<Vec<_>>();
    let mut frequency = [0usize; 12];
    for entry in documents {
        if filter.is_some_and(|kind| entry.doc.kind != kind) {
            continue;
        }
        n += 1;
        total += entry.count;
        let mut tf = [0u8; 12];
        let mut matches = 0;
        for (i, key) in keys.iter().enumerate() {
            tf[i] = entry.frequency(*key);
            if tf[i] > 0 {
                frequency[i] += 1;
                matches += 1;
            }
        }
        if matches > 0 || terms.is_empty() && query.trim().is_empty() {
            candidates.push((entry, tf, matches, 0.0f32));
        }
    }
    let avg = total.max(1) as f32 / n.max(1) as f32;
    let idf = frequency.map(|f| ak::math::log((n as f32 + 1.) / (f as f32 + 0.5)));
    for (entry, tf, matches, score) in &mut candidates {
        let k = 1.2 * (0.25 + 0.75 * (entry.count as f32 / avg));
        for (i, count) in tf.iter().enumerate().take(keys.len()) {
            let f = f32::from(*count);
            *score += idf[i] * f * 2.2 / (f + k);
        }
        if *matches == terms.len() {
            *score *= 1.6;
        }
    }
    candidates.sort_by(|a, b| b.3.total_cmp(&a.3).then_with(|| b.0.doc.at.cmp(&a.0.doc.at)));
    // Keep the best rank for an exact address, the live tab as its action
    // and, where available, the archived excerpt. Preserve distinct query
    // strings and hash routes. The separate filters still expose each row.
    let mut web = HashMap::new();
    if filter.is_none() {
        for (entry, ..) in &candidates {
            let d = &entry.doc;
            if !d.url.is_empty() {
                let pair = web.entry(&d.url).or_insert((None, None));
                match d.kind {
                    Kind::Tab => {
                        pair.0.get_or_insert(d);
                    }
                    Kind::Page => {
                        pair.1.get_or_insert(d);
                    }
                    _ => {}
                }
            }
        }
    }
    let mut seen = HashSet::new();
    let mut rows = Vec::new();
    for (entry, _, _, _) in candidates {
        if rows.len() >= limit.min(50) {
            break;
        }
        let best = &entry.doc;
        let (live, saved) = web.get(&best.url).copied().unwrap_or_default();
        if filter.is_none() && !best.url.is_empty() && !seen.insert(&best.url) {
            continue;
        }
        let d = live.or(saved).unwrap_or(best);
        let (title, emphasis) = excerpt(&d.title, &terms, false);
        let (mut snippet, mut marks) = excerpt(&saved.unwrap_or(d).text, &terms, true);
        if !terms.is_empty() && emphasis.is_empty() && marks.is_empty() {
            (snippet, marks) = excerpt(&d.text, &terms, true);
        } else if live.is_some() && saved.is_some() {
            let prefix = "Archived · ";
            snippet.insert_str(0, prefix);
            for (at, _) in &mut marks {
                *at += prefix.encode_utf16().count();
            }
        }
        if !terms.is_empty() && emphasis.is_empty() && marks.is_empty() {
            continue;
        }
        rows.push(json!({"kind":d.kind,"id":d.id,"title":title,"titleMarks":emphasis,
            "snippet":snippet,"marks":marks,"url":d.url,"at":d.at}));
    }
    Value::Array(rows)
}

#[cfg(test)]
mod tests {
    use super::*;
    fn document(id: &str, title: &str, text: &str, at: u64) -> Indexed {
        Indexed::new(Document {
            kind: Kind::Page,
            id: id.into(),
            url: String::new(),
            title: title.into(),
            text: text.into(),
            at,
        })
    }
    #[test]
    fn lexical_ranking_prefers_complete_matches_and_handles_question_phrasing() {
        let items = [
            document("a", "Northern tide", "Coast and kelp", 2),
            document("b", "Coast", "Northern coast", 3),
            document("c", "Kelp", "A southern tide", 9),
        ];
        let rows = rank(items.iter(), "Where did I read about northern kelp?", None, 20);
        assert_eq!(rows[0]["id"], "a");
        assert_eq!(rows.as_array().unwrap().len(), 3);
        assert_eq!(rank(items.iter(), "KELP", Some(Kind::Note), 20), json!([]));
        assert_eq!(rank(items.iter(), "", None, 20)[0]["id"], "c");
    }

    #[test]
    fn one_hit_per_address_retains_tab_action_body_match_and_source_filters() {
        let mut items = [
            document("archive", "Blue kelp", "Kelp among shells", 2),
            document("visit", "Blue kelp", "field.example", 4),
            document("tab", "Blue kelp", "field.example", 1),
            document("other", "Other kelp", "field.example", 3),
        ];
        for entry in &mut items {
            entry.doc.url = "https://field.example/#/a".into();
        }
        items[1].doc.kind = Kind::History;
        items[2].doc.kind = Kind::Tab;
        items[3].doc.kind = Kind::Tab;
        items[3].doc.url = "https://field.example/#/b".into();
        let rows = rank(items.iter(), "kelp", None, 10);
        assert_eq!(rows.as_array().unwrap().len(), 2);
        let hit = rows.as_array().unwrap().iter().find(|r| r["id"] == "tab").unwrap();
        assert_eq!(hit["snippet"], "Archived · Kelp among shells");
        assert_eq!(hit["marks"], json!([[11, 4]]));
        assert_eq!(rank(items.iter(), "kelp", Some(Kind::History), 10)[0]["id"], "visit");
        assert_eq!(rank(items.iter(), "shells", None, 10)[0]["kind"], "page");
    }

    #[test]
    fn query_cost_on_a_full_archive() {
        if std::env::var_os("EPOCH_RECALL_BENCH").is_none() {
            return;
        }
        use std::time::Instant;
        let started = Instant::now();
        let items: Vec<_> = (0..2000)
            .map(|n| {
                let mut text = String::new();
                for j in 0..180 {
                    use std::fmt::Write;
                    write!(
                        text,
                        "Among the rocks at low tide we found sample{} with shellfish. ",
                        (n * 17 + j) % 1193
                    )
                    .unwrap();
                }
                if n % 17 == 0 {
                    text.push_str("Purple urchins shelter in the kelp.");
                }
                document(&n.to_string(), &format!("Coastal notebook {n}"), &text, n as u64)
            })
            .collect();
        let indexed = started.elapsed();
        let bytes: usize = items.iter().map(|item| item.doc.text.len()).sum();
        let index: usize = items.iter().map(|item| item.words.len() * 8).sum();
        let queries = [
            "coastal",
            "at low tide",
            "where did I read about purple urchins?",
            "missing",
            "sample1190",
            "",
        ];
        let mut times = Vec::new();
        for needle in queries.iter().cycle().take(120) {
            let started = Instant::now();
            let result = rank(items.iter(), needle, None, 40);
            times.push(started.elapsed().as_micros());
            assert_eq!(
                result.as_array().unwrap().len(),
                if *needle == "missing" { 0 } else { 40 }
            );
        }
        times.sort_unstable();
        eprintln!(
            "Recall benchmark: 2000 pages, {bytes} text bytes, {index} word table bytes, index {indexed:?}, 120 searches p50 {}us p95 {}us max {}us",
            times[60], times[113], times[119]
        );
    }

    #[test]
    fn snippets_avoid_broken_unicode_and_use_display_offsets() {
        let input = format!("{}🌊 Coast 🌱 kelp {}", "波".repeat(90), "波".repeat(120));
        let (display, marks) = excerpt(&input, &["kelp".into()], true);
        assert!(display.starts_with('…') && display.ends_with('…'));
        let units = display.encode_utf16().collect::<Vec<_>>();
        let (start, size) = marks[0];
        assert_eq!(String::from_utf16(&units[start..start + size]).unwrap(), "kelp");
        assert_eq!(clean(" \tcoast\u{202e}  🌊  ", 7), "coast");
        let text = "Waves 🌊 underwater";
        assert_eq!(excerpt(text, &["underwater".into()], false).1, vec![(9, 10)]);
    }
}
