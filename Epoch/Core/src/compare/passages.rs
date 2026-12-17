/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Rank real passages, never synthesize answers. Selection and scoring operate on
//! UTF-8 bytes. Ranges cross into the page as UTF-16 offsets for the DOM.

use serde::Serialize;

const WIDTH: usize = 620;
const KEEP: usize = 4;
const MAX_HITS: usize = 24;

#[derive(Debug, Serialize)]
pub(crate) struct Passage {
    pub id: String,
    pub text: String,
    pub ranges: Vec<(usize, usize)>,
    pub link: String,
}

fn tokens(value: &str) -> impl Iterator<Item = (usize, &str)> {
    // Split on punctuation, but retain C++, C# and product numbers as a single token.
    let mut start = None;
    value
        .char_indices()
        .chain(std::iter::once((value.len(), ' ')))
        .filter_map(move |(offset, ch)| {
            if ch.is_alphanumeric() || (start.is_some() && matches!(ch, '+' | '#')) {
                start.get_or_insert(offset);
                return None;
            }
            let first = start.take()?;
            Some((first, &value[first..offset]))
        })
}

pub(crate) fn terms(query: &str) -> Vec<String> {
    let mut unique = Vec::new();
    for (_, word) in tokens(query) {
        let lower = word.to_lowercase();
        if !unique.contains(&lower) {
            unique.push(lower);
        }
        if unique.len() == 24 {
            break;
        }
    }
    unique
}

fn pieces(text: &str) -> impl Iterator<Item = &str> {
    text.split("\n\n").flat_map(|mut rest| {
        std::iter::from_fn(move || {
            rest = rest.trim_start();
            if rest.is_empty() {
                return None;
            }
            let mut end = rest.floor_char_boundary(WIDTH);
            if end < rest.len() {
                let prefix = &rest[..end];
                let sentence = [". ", "! ", "? ", "。"]
                    .into_iter()
                    .filter_map(|s| prefix.rfind(s).map(|pos| pos + s.len()))
                    .max()
                    .filter(|pos| *pos > WIDTH / 3);
                end = sentence
                    .or_else(|| prefix.rfind(char::is_whitespace).filter(|pos| *pos > WIDTH / 3))
                    .unwrap_or(end);
            }
            let (piece, tail) = rest.split_at(end);
            rest = tail;
            Some(piece.trim_end())
        })
    })
}

fn score(text: &str, terms: &[String]) -> (u32, u32, Vec<(usize, usize)>) {
    let mut matched = 0u32;
    let mut ranges = Vec::new();
    let mut from = 0;
    let mut offset = 0;
    if !terms.is_empty() {
        for (start, word) in tokens(text) {
            let lower = word.to_lowercase();
            let Some(i) = terms.iter().position(|term| &lower == term) else {
                continue;
            };
            matched |= 1 << i;
            if ranges.len() < MAX_HITS {
                offset += text[from..start].encode_utf16().count();
                from = start;
                ranges.push((offset, word.encode_utf16().count()));
            }
        }
        if matched == 0 {
            return (0, 0, ranges);
        }
    }
    // A match on more distinct terms always wins over a repeated word.
    // Without a query, give a small advantage to substantial, concrete passages.
    let detail = u32::from(text.len() >= 45) * 4 + u32::from(text.bytes().any(|b| b.is_ascii_digit())) * 2;
    (
        1 + matched.count_ones() * 100 + ranges.len() as u32 + detail,
        matched,
        ranges,
    )
}

fn citation(url: &str, text: &str) -> String {
    // Preserve hash-routed applications. Never reinterpret punctuation in a quote as
    // a second text directive or as a prefix/suffix separator.
    if url.contains('#') {
        return url.to_owned();
    }
    let mut out = format!("{url}#:~:text=");
    let quote = text.split_whitespace().take(17).collect::<Vec<_>>().join(" ");
    let quote = &quote[..quote.floor_char_boundary(180)];
    if quote.is_empty() {
        return url.to_owned();
    }
    for byte in quote.bytes() {
        if byte.is_ascii_alphanumeric() || matches!(byte, b'_' | b'.' | b'~') {
            out.push(byte as char);
        } else {
            const HEX: &[u8] = b"0123456789ABCDEF";
            out.push('%');
            out.push(HEX[(byte >> 4) as usize] as char);
            out.push(HEX[(byte & 15) as usize] as char);
        }
    }
    if out.len() <= 4096 { out } else { url.to_owned() }
}

pub(crate) fn extract(url: &str, body: &str, terms: &[String]) -> Vec<Passage> {
    // A long pricing section must not displace a single line about cancellation.
    // First cover as many distinct query terms as possible, then fill by score.
    // Hold slices until selection so only the four winners need links and IDs.
    let mut ranked = pieces(body)
        .filter_map(|text| {
            let (weight, mask, ranges) = score(text, terms);
            (weight != 0).then_some((text, weight, mask, ranges))
        })
        .collect::<Vec<_>>();
    let mut result = Vec::new();
    let mut covered = 0u32;
    while !ranked.is_empty() && result.len() < KEEP {
        let (index, _) = ranked
            .iter()
            .enumerate()
            .max_by_key(|(index, (_, weight, mask, _))| {
                ((mask & !covered).count_ones(), *weight, std::cmp::Reverse(*index))
            })
            .unwrap();
        let (text, _, mask, ranges) = ranked.remove(index);
        covered |= mask;
        ranked.retain(|(value, ..)| *value != text);
        result.push((
            mask.trailing_zeros(),
            Passage {
                id: super::id(),
                link: citation(url, text),
                text: text.into(),
                ranges,
            },
        ));
    }
    // Read each column in the same topic order whenever sources permit.
    result.sort_by_key(|(term, _)| *term);
    result.into_iter().map(|(_, snippet)| snippet).collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exact_terms_and_distinct_matches_outweigh_repetition() {
        let query = terms("rate, Cabin, cabin");
        let body = "rate rate rate rate\n\nAvailable for corporate guests\n\nCabin rate €40\n\nCabin rate €40";
        let result = extract("https://a.test/", body, &query);
        assert_eq!(result.len(), 2);
        assert_eq!(result[0].text, "Cabin rate €40");
        assert!(extract("https://a.test/", body, &terms("missing")).is_empty());
    }
    #[test]
    fn topics_keep_their_order_and_a_rare_term_is_not_crowded_out() {
        let result = extract(
            "https://a.test/",
            "fare €5\n\nfare €3\n\nfare €10\n\nfare €8\n\nbikes welcome",
            &terms("bikes fare"),
        );
        assert_eq!(result.len(), 4);
        assert_eq!(result[0].text, "bikes welcome");
        assert_eq!(result[1].text, "fare €5");
    }
    #[test]
    fn unicode_matches_and_text_fragment_directives_use_the_right_offsets() {
        let result = extract("https://a.test/", "🌲 Éire, À-la & c++ 🔍", &terms("ÉIRE C++"));
        assert_eq!(result[0].ranges, [(3, 4), (16, 3)]);
        assert_eq!(
            result[0].link,
            "https://a.test/#:~:text=%F0%9F%8C%B2%20%C3%89ire%2C%20%C3%80%2Dla%20%26%20c%2B%2B%20%F0%9F%94%8D"
        );
        assert_eq!(citation("https://a.test/#/route", "a, b"), "https://a.test/#/route");
        assert_eq!(
            citation("https://a.test/", "x&text=bad"),
            "https://a.test/#:~:text=x%26text%3Dbad"
        );
    }
    #[test]
    fn long_sections_do_not_split_utf8_or_drop_the_last_words() {
        let text = "ポ".repeat(9000) + " is followed by a ferry.";
        assert!(pieces(&text).all(|s| s.len() <= WIDTH));
        let result = extract("https://a.test/", &text, &terms("ferry"));
        assert_eq!(result.len(), 1);
        assert!(result[0].text.ends_with("ferry."));
        let huge = "fee\n\n".repeat(10000);
        assert_eq!(extract("https://a.test/", &huge, &[]).len(), 1);
    }
}
