/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Shared wire format between the profile and WebContent. No excerpt, title,
// URL or neighbouring text has to be kept for a later visit.
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};

pub(super) const PER_PAGE: usize = 32;
pub(super) const MAX_BYTES: usize = 4000;

#[derive(Clone, Debug, Eq, PartialEq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Fingerprint {
    pub(super) bytes: usize,
    pub(super) filter: u16,
    pub(super) tail: u16,
    pub(super) digest: String,
    pub(super) context: [u32; 4],
}

pub(super) fn digest(text: &str) -> String {
    format!("{:x}", Sha256::digest(text))
}

pub(super) fn normalize(text: &str) -> Option<String> {
    let quote = text.split_whitespace().collect::<Vec<_>>().join(" ");
    (!quote.is_empty()
        && quote.len() <= MAX_BYTES
        && quote.chars().count() <= 1000
        && !quote
            .chars()
            .any(|c| c.is_control() || matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}')))
    .then_some(quote)
}

// Only a cheap rejection filter. A hit always has to match the *entire*
// SHA-256 digest and be the unique best location in the rendered document.
pub(super) fn tag(bytes: &[u8]) -> u16 {
    // At most eight bytes, selected in constant time even for long passages.
    let mut word = [0; 8];
    word[..bytes.len()].copy_from_slice(bytes);
    (u64::from_le_bytes(word).wrapping_mul(0x9e37_79b9_7f4a_7c15) >> 48) as u16
}

fn suffix(bytes: &[u8]) -> u16 {
    let width = bytes.len().min(8);
    let mid = (bytes.len() - width) / 2;
    tag(&bytes[bytes.len() - width..]) ^ tag(&bytes[mid..mid + width]).rotate_left(5)
}

impl Fingerprint {
    pub(super) fn valid(&self) -> bool {
        (1..=MAX_BYTES).contains(&self.bytes)
            && self.digest.len() == 64
            && self
                .digest
                .bytes()
                .all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase())
    }

    pub(super) fn matches(&self, quote: &str) -> bool {
        self.bytes == quote.len()
            && self.filter == tag(&quote.as_bytes()[..quote.len().min(8)])
            && self.tail == suffix(quote.as_bytes())
            && self.digest == digest(quote)
    }

    pub(super) fn from_parts(before: &str, quote: &str, after: &str) -> Self {
        Self {
            bytes: quote.len(),
            filter: tag(&quote.as_bytes()[..quote.len().min(8)]),
            tail: suffix(quote.as_bytes()),
            digest: digest(quote),
            context: context(before, after),
        }
    }
}

pub(super) fn context(before: &str, after: &str) -> [u32; 4] {
    fn hint(text: &str) -> u32 {
        u32::from_be_bytes(Sha256::digest(text)[0..4].try_into().unwrap())
    }
    let left = |count| &before[before.char_indices().rev().nth(count).map_or(0, |(i, _)| i)..];
    let right = |count| &after[..after.char_indices().nth(count).map_or(after.len(), |(i, _)| i)];
    [hint(left(11)), hint(right(12)), hint(left(39)), hint(right(40))]
}
