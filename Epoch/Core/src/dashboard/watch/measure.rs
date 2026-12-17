/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Both processes independently parse a single measurement and verify its
//! units. A scoreline, range, date or account identifier is never summed.
use serde::{Deserialize, Serialize};

#[derive(Clone, Debug, Eq, PartialEq, Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Units {
    pub before: String,
    pub after: String,
}

#[derive(Clone, Debug, PartialEq, Eq, Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
pub(crate) struct Locator {
    pub tag: String,
    pub key: String,
    pub region: String,
    pub anchor: String,
    pub path: String,
    pub units: Option<Units>,
}

fn digest(s: &str) -> bool {
    s.len() == 32 && s.bytes().all(|b| b.is_ascii_hexdigit())
}

impl Locator {
    pub fn valid(&self) -> bool {
        !self.tag.is_empty()
            && self.tag.len() <= 32
            && self
                .tag
                .bytes()
                .all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == b'-')
            && digest(&self.path)
            && [&self.key, &self.region, &self.anchor]
                .iter()
                .all(|s| s.is_empty() || digest(s))
            && (!self.key.is_empty() || !self.anchor.is_empty() || !self.region.is_empty())
            && self.units.as_ref().is_none_or(|u| {
                u.before.len() + u.after.len() <= 120 && !u.before.chars().chain(u.after.chars()).any(char::is_control)
            })
    }
}

/// Parse grouped numbers conservatively. Dot is the default decimal marker.
/// Accept a trailing decimal comma and unambiguous European grouping.
fn decimal(s: &str) -> Option<f64> {
    let n = s.matches(',').count();
    let dots = s.matches('.').count();
    let separator = match (s.rfind(','), s.rfind('.')) {
        (Some(c), Some(d)) if c > d => Some(','),
        (Some(_), Some(_)) => Some('.'),
        (Some(c), None) if n == 1 && (s.len() - c - 1 != 3 || &s[..c] == "0") => Some(','),
        (None, Some(_)) if dots == 1 => Some('.'),
        _ => None,
    };
    let (whole, tail) = if let Some(decimal) = separator {
        let (whole, fraction) = s.split_once(decimal)?;
        if fraction.is_empty() || !fraction.bytes().all(|b| b.is_ascii_digit()) {
            return None;
        }
        (whole, fraction)
    } else {
        (s, "")
    };
    let mut groups = whole.split([',', '.', ' ', '\'']);
    let mut digits = groups.next()?.to_owned();
    if digits.is_empty() || (digits.len() > 1 && digits.starts_with('0')) {
        return None;
    }
    for (i, group) in groups.enumerate() {
        if i == 0 && digits.len() > 3 || group.len() != 3 {
            return None;
        }
        digits.push_str(group);
    }
    if digits.len() + tail.len() > 15 {
        return None;
    }
    if !tail.is_empty() {
        digits.push('.');
        digits.push_str(tail);
    }
    digits.parse::<f64>().ok().filter(|v| v.is_finite())
}

pub(crate) fn reading(text: &str) -> Option<(Units, f64)> {
    let first = text.find(|c: char| c.is_ascii_digit())?;
    let end = text.rfind(|c: char| c.is_ascii_digit())? + 1;
    let raw = &text[first..end];
    if !raw
        .bytes()
        .all(|c| c.is_ascii_digit() || matches!(c, b'.' | b',' | b' ' | b'\''))
    {
        return None;
    }
    let before = text[..first].trim_end();
    let after = text[end..].trim_start();
    if before.ends_with(['.', ',']) {
        return None;
    }
    let sign = before.chars().next_back().filter(|c| matches!(c, '-' | '−' | '+'));
    let before = if let Some(sign) = sign {
        before[..before.len() - sign.len_utf8()].trim_end()
    } else {
        before
    };
    if before.len() + after.len() > 120 {
        return None;
    }
    let mut value = decimal(raw)?;
    if matches!(sign, Some('-' | '−')) {
        value = -value;
    }
    Some((
        Units {
            before: before.to_string(),
            after: after.to_string(),
        },
        value,
    ))
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn amounts_units_grouping_and_signs() {
        for (text, expected) in [
            ("€1,234.50", 1234.5),
            ("1.234,50 €", 1234.5),
            ("−4.5 °C", -4.5),
            ("1 234 567 km", 1234567.),
            ("0,123 m", 0.123),
            ("+12.6%", 12.6),
            ("$ 1,004", 1004.),
        ] {
            assert_eq!(reading(text).unwrap().1, expected, "{text}");
        }
        assert_eq!(reading("−12.4 m").unwrap().0, reading("0 m").unwrap().0);
        for text in [
            "2 - 3",
            "1/2",
            "12:30",
            "0.1.1",
            "23 24",
            "11.6 to 13.4",
            "April 3, 2026",
            "01234",
            "0034 123 5678",
            ".15",
            "23:42 BST",
            "Open",
        ] {
            assert_eq!(reading(text), None, "{text}");
        }
    }
}
