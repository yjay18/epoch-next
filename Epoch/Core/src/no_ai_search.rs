/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Rewrites top-level search engine result URLs to their AI-free variants while Chat is off.

use url::Url;

fn is_two_ascii_lowercase(label: &str) -> bool {
    label.len() == 2 && label.bytes().all(|b| b.is_ascii_lowercase())
}

fn is_google_search_host(host: &str) -> bool {
    let without_www = host.strip_prefix("www.").unwrap_or(host);
    let Some(tld) = without_www.strip_prefix("google.") else {
        return false;
    };
    if tld == "com" || tld == "cat" || is_two_ascii_lowercase(tld) {
        return true;
    }
    let Some((second_level, cc)) = tld.split_once('.') else {
        return false;
    };
    matches!(second_level, "co" | "com") && is_two_ascii_lowercase(cc)
}

fn has_non_empty_q(url: &Url) -> bool {
    url.query_pairs()
        .any(|(key, value)| key == "q" && !value.trim().is_empty())
}

fn has_minus_ai_token(query: &str) -> bool {
    query
        .split_whitespace()
        .any(|token| token.eq_ignore_ascii_case("-ai"))
}

fn rewrite_google(mut parsed: Url) -> Option<String> {
    if parsed.path() != "/search" {
        return None;
    }
    let pairs: Vec<(String, String)> = parsed
        .query_pairs()
        .map(|(k, v)| (k.into_owned(), v.into_owned()))
        .collect();
    if pairs.iter().any(|(k, v)| k == "udm" && v == "50") {
        let updated = pairs.into_iter().map(|(k, v)| {
            if k == "udm" && v == "50" {
                (k, "14".to_owned())
            } else {
                (k, v)
            }
        });
        parsed.query_pairs_mut().clear().extend_pairs(updated);
        return Some(parsed.into());
    }
    let has_udm_or_tbm = pairs.iter().any(|(k, _)| k == "udm" || k == "tbm");
    let has_q = pairs.iter().any(|(k, v)| k == "q" && !v.trim().is_empty());
    if !has_udm_or_tbm && has_q {
        parsed.query_pairs_mut().append_pair("udm", "14");
        return Some(parsed.into());
    }
    None
}

fn rewrite_bing(mut parsed: Url) -> Option<String> {
    match parsed.path() {
        "/search" => {
            let pairs: Vec<(String, String)> = parsed
                .query_pairs()
                .map(|(k, v)| (k.into_owned(), v.into_owned()))
                .collect();
            let needs_rewrite = pairs
                .iter()
                .any(|(k, v)| k == "q" && !v.trim().is_empty() && !has_minus_ai_token(v));
            if !needs_rewrite {
                return None;
            }
            let updated = pairs.into_iter().map(|(k, v)| {
                if k == "q" && !v.trim().is_empty() && !has_minus_ai_token(&v) {
                    (k, format!("{v} -ai"))
                } else {
                    (k, v)
                }
            });
            parsed.query_pairs_mut().clear().extend_pairs(updated);
            Some(parsed.into())
        }
        "/copilotsearch" => {
            let q = parsed
                .query_pairs()
                .find(|(k, v)| k == "q" && !v.trim().is_empty())
                .map(|(_, v)| v.into_owned())?;
            let next_q = if has_minus_ai_token(&q) {
                q
            } else {
                format!("{q} -ai")
            };
            parsed.set_host(Some("www.bing.com")).ok()?;
            parsed.set_path("/search");
            parsed.set_fragment(None);
            parsed.query_pairs_mut().clear().append_pair("q", &next_q);
            Some(parsed.into())
        }
        _ => None,
    }
}

fn rewrite_host_with_q(mut parsed: Url, target_host: &str) -> Option<String> {
    if !has_non_empty_q(&parsed) {
        return None;
    }
    parsed.set_host(Some(target_host)).ok()?;
    Some(parsed.into())
}

/// Rewrites a search results URL to its AI-free page, or returns `None` if unchanged.
pub(crate) fn no_ai_search_url(url: &str) -> Option<String> {
    let parsed = Url::parse(url).ok()?;
    if !matches!(parsed.scheme(), "http" | "https") {
        return None;
    }
    let host = parsed.host_str()?;
    if is_google_search_host(host) {
        return rewrite_google(parsed);
    }
    if matches!(host, "bing.com" | "www.bing.com") {
        return rewrite_bing(parsed);
    }
    if matches!(host, "duckduckgo.com" | "www.duckduckgo.com") {
        return rewrite_host_with_q(parsed, "noai.duckduckgo.com");
    }
    if host == "search.brave.com" {
        return rewrite_host_with_q(parsed, "noai.search.brave.com");
    }
    None
}

#[cfg(test)]
mod tests {
    use super::no_ai_search_url;
    use url::Url;

    fn assert_rewrites(input: &str, expected: &str) {
        let rewritten = no_ai_search_url(input).unwrap_or_else(|| panic!("expected rewrite for {input}"));
        assert_eq!(rewritten, expected);
        assert_eq!(no_ai_search_url(&rewritten), None, "rewrite must be idempotent for {rewritten}");
    }

    fn assert_unchanged(input: &str) {
        assert_eq!(no_ai_search_url(input), None, "expected no rewrite for {input}");
    }

    fn query_value(url: &Url, key: &str) -> Option<String> {
        url.query_pairs()
            .find(|(k, _)| k == key)
            .map(|(_, v)| v.into_owned())
    }

    #[test]
    fn google_vectors_and_lookalikes() {
        assert_rewrites(
            "https://www.google.com/search?q=cats",
            "https://www.google.com/search?q=cats&udm=14",
        );
        assert_rewrites(
            "https://www.google.co.uk/search?q=cats&hl=en",
            "https://www.google.co.uk/search?q=cats&hl=en&udm=14",
        );
        assert_rewrites(
            "https://google.ie/search?q=cats",
            "https://google.ie/search?q=cats&udm=14",
        );
        assert_rewrites(
            "https://www.google.com.au/search?q=cats",
            "https://www.google.com.au/search?q=cats&udm=14",
        );
        assert_rewrites(
            "http://google.de/search?q=cats",
            "http://google.de/search?q=cats&udm=14",
        );
        assert_rewrites(
            "https://www.google.com/search?q=cats&udm=50",
            "https://www.google.com/search?q=cats&udm=14",
        );
        assert_rewrites(
            "https://www.google.com/search?udm=50",
            "https://www.google.com/search?udm=14",
        );

        assert_unchanged("https://www.google.com/search?q=cats&udm=2");
        assert_unchanged("https://www.google.com/search?q=cats&tbm=nws");
        assert_unchanged("https://www.google.com/search?q=cats&udm=14");
        assert_unchanged("https://www.google.com/search");
        assert_unchanged("https://www.google.com/search?q=");
        assert_unchanged("https://www.google.com/maps?q=cats");
        assert_unchanged("https://notgoogle.com/search?q=cats");
        assert_unchanged("https://google.evil.com/search?q=cats");
        assert_unchanged("https://sub.google.com/search?q=cats");
        assert_unchanged("ftp://www.google.com/search?q=cats");
    }

    #[test]
    fn duckduckgo_and_brave_vectors() {
        assert_rewrites(
            "https://duckduckgo.com/?q=cats&ia=web",
            "https://noai.duckduckgo.com/?q=cats&ia=web",
        );
        assert_rewrites(
            "http://www.duckduckgo.com/?q=cats#top",
            "http://noai.duckduckgo.com/?q=cats#top",
        );
        assert_unchanged("https://duckduckgo.com/");
        assert_unchanged("https://noai.duckduckgo.com/?q=cats");

        assert_rewrites(
            "https://search.brave.com/search?q=cats&source=web",
            "https://noai.search.brave.com/search?q=cats&source=web",
        );
        assert_rewrites(
            "http://search.brave.com/search?q=cats#results",
            "http://noai.search.brave.com/search?q=cats#results",
        );
        assert_unchanged("https://noai.search.brave.com/search?q=cats");
        assert_unchanged("https://search.brave.com/search");
    }

    #[test]
    fn bing_vectors() {
        let rewritten = no_ai_search_url("https://www.bing.com/search?q=cats&form=QBLH").unwrap();
        let parsed = Url::parse(&rewritten).unwrap();
        assert_eq!(parsed.scheme(), "https");
        assert_eq!(parsed.host_str(), Some("www.bing.com"));
        assert_eq!(parsed.path(), "/search");
        assert_eq!(query_value(&parsed, "q").as_deref(), Some("cats -ai"));
        assert_eq!(query_value(&parsed, "form").as_deref(), Some("QBLH"));
        assert_eq!(no_ai_search_url(&rewritten), None);

        assert_unchanged("https://www.bing.com/search?q=cats+-AI");
        assert_unchanged("https://www.bing.com/search?q=cats%20-ai");
        assert_unchanged("https://bing.com/search");

        let copilot = no_ai_search_url("https://www.bing.com/copilotsearch?q=cats&form=QBLH").unwrap();
        let copilot_parsed = Url::parse(&copilot).unwrap();
        assert_eq!(copilot_parsed.scheme(), "https");
        assert_eq!(copilot_parsed.host_str(), Some("www.bing.com"));
        assert_eq!(copilot_parsed.path(), "/search");
        assert_eq!(query_value(&copilot_parsed, "q").as_deref(), Some("cats -ai"));
        assert_eq!(query_value(&copilot_parsed, "form"), None);
        assert_eq!(no_ai_search_url(&copilot), None);

        assert_unchanged("https://www.bing.com/images/search?q=cats");
    }
}
