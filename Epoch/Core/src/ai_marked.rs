/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Deterministic AI-marked content policy, redirect unwrapping, search host recognition,
//! verified platform rules, and bundled AI-site list.

use base64::Engine as _;
use base64::engine::general_purpose::STANDARD_NO_PAD;
use serde::Serialize;
use std::collections::{HashMap, HashSet};
use std::sync::{Mutex, OnceLock};
use url::Url;

const BUILT_IN_AI_SITES_RAW: &str = include_str!("../data/ai-sites.txt");

#[derive(Clone, Copy, Serialize)]
pub(crate) struct PlatformRule {
    pub host: &'static str,
    pub item: &'static str,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub target: Option<&'static str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub action: Option<&'static str>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub require: Option<&'static str>,
    pub mark: &'static str,
}

// Verified public-page platform label rules (matching Epoch Browser commit 0566d580).
const PLATFORM_RULES: &[PlatformRule] = &[
    // YouTube watch page altered/synthetic disclosure (distinct from auto-dubbing answer/15569972)
    PlatformRule {
        host: "youtube.com",
        item: "ytd-watch-flexy",
        target: Some("#movie_player"),
        action: Some("blur"),
        require: None,
        mark: r#"how-this-was-made-section-view-model a[href*="support.google.com/youtube/answer/15447836"]"#,
    },
    // YouTube Shorts altered/synthetic disclosure
    PlatformRule {
        host: "youtube.com",
        item: "ytd-shorts",
        target: Some("#shorts-player"),
        action: Some("blur"),
        require: None,
        mark: r#"how-this-was-made-section-view-model a[href*="support.google.com/youtube/answer/15447836"]"#,
    },
    // Pixiv tag search artwork/novel cards
    PlatformRule {
        host: "pixiv.net",
        item: "li",
        target: None,
        action: None,
        require: Some(r#"a[href*="/artworks/"], a[href*="/novel/"]"#),
        mark: r#"a[href*="pixiv.help/hc/articles/11866167926809"]"#,
    },
    // Pixiv artwork detail page disclosure
    PlatformRule {
        host: "pixiv.net",
        item: "main section",
        target: Some("figure"),
        action: Some("blur"),
        require: None,
        mark: r#"figcaption a[href*="pixiv.help/hc/articles/11866167926809"]"#,
    },
];

#[derive(Default)]
struct TestHostOverrides {
    search: HashMap<String, String>,
    platforms: HashMap<String, String>,
}

static TEST_HOSTS: OnceLock<Mutex<TestHostOverrides>> = OnceLock::new();
static BUILT_IN_CACHE: OnceLock<Vec<String>> = OnceLock::new();

fn test_hosts() -> &'static Mutex<TestHostOverrides> {
    TEST_HOSTS.get_or_init(|| Mutex::new(TestHostOverrides::default()))
}

pub(crate) fn set_test_hosts(
    search_host: &str,
    search_engine: &str,
    platform_host: &str,
    platform_target: &str,
) {
    let mut guard = test_hosts().lock().unwrap_or_else(|e| e.into_inner());
    let sh = search_host.trim().to_ascii_lowercase();
    let se = search_engine.trim().to_ascii_lowercase();
    if !sh.is_empty() && matches!(se.as_str(), "google" | "bing" | "ddg") {
        guard.search.insert(sh, se);
    }
    let ph = platform_host.trim().to_ascii_lowercase();
    let pt = platform_target.trim().to_ascii_lowercase();
    if !ph.is_empty() && !pt.is_empty() {
        guard.platforms.insert(ph, pt);
    }
}

pub(crate) fn clear_test_hosts() {
    let mut guard = test_hosts().lock().unwrap_or_else(|e| e.into_inner());
    guard.search.clear();
    guard.platforms.clear();
}

/// Parses an AI-sites list (`!` comments and blanks ignored; leading `.` stripped; deduplicated).
pub(crate) fn parse_ai_sites(text: &str) -> Vec<String> {
    let mut out = Vec::new();
    let mut seen = HashSet::new();
    for raw in text.lines() {
        let trimmed = raw.trim().to_lowercase();
        let entry = trimmed.trim_start_matches('.');
        if entry.is_empty() || entry.starts_with('!') || !seen.insert(entry.to_owned()) {
            continue;
        }
        out.push(entry.to_owned());
    }
    out
}

pub(crate) fn built_in_sites() -> &'static [String] {
    BUILT_IN_CACHE.get_or_init(|| parse_ai_sites(BUILT_IN_AI_SITES_RAW))
}

pub(crate) fn host_of(raw_url: &str) -> Option<String> {
    let parsed = Url::parse(raw_url).ok()?;
    if !matches!(parsed.scheme(), "http" | "https") {
        return None;
    }
    let host = parsed.host_str()?.to_ascii_lowercase();
    let trimmed = host.trim_end_matches('.');
    if trimmed.is_empty() {
        None
    } else {
        Some(trimmed.to_owned())
    }
}

fn is_two_ascii_lowercase(label: &str) -> bool {
    label.len() == 2 && label.bytes().all(|b| b.is_ascii_lowercase())
}

fn is_google_host(host: &str) -> bool {
    let without_www = host.strip_prefix("www.").unwrap_or(host);
    let Some(tld) = without_www.strip_prefix("google.") else {
        return false;
    };
    if tld == "com" || is_two_ascii_lowercase(tld) {
        return true;
    }
    let Some((second_level, cc)) = tld.split_once('.') else {
        return false;
    };
    matches!(second_level, "co" | "com") && is_two_ascii_lowercase(cc)
}

fn is_bing_host(host: &str) -> bool {
    matches!(host, "bing.com" | "www.bing.com")
}

fn is_ddg_host(host: &str) -> bool {
    matches!(
        host,
        "duckduckgo.com"
            | "www.duckduckgo.com"
            | "noai.duckduckgo.com"
            | "html.duckduckgo.com"
            | "lite.duckduckgo.com"
    )
}

pub(crate) fn search_engine_of(raw_url: &str) -> Option<&'static str> {
    let host = host_of(raw_url)?;
    {
        let guard = test_hosts().lock().unwrap_or_else(|e| e.into_inner());
        if let Some(mapped) = guard.search.get(&host) {
            return match mapped.as_str() {
                "google" => Some("google"),
                "bing" => Some("bing"),
                "ddg" => Some("ddg"),
                _ => None,
            };
        }
    }
    if is_google_host(&host) {
        return Some("google");
    }
    if is_bing_host(&host) {
        return Some("bing");
    }
    if is_ddg_host(&host) {
        return Some("ddg");
    }
    None
}

fn test_search_engine_matches(host: &str, engine: &str) -> bool {
    let guard = test_hosts().lock().unwrap_or_else(|e| e.into_inner());
    guard.search.get(host).is_some_and(|v| v == engine)
}

pub(crate) fn platforms_for(raw_url: &str) -> Vec<&'static PlatformRule> {
    let Some(raw_host) = host_of(raw_url) else {
        return Vec::new();
    };
    let host = {
        let guard = test_hosts().lock().unwrap_or_else(|e| e.into_inner());
        guard
            .platforms
            .get(&raw_host)
            .cloned()
            .unwrap_or(raw_host)
    };
    PLATFORM_RULES
        .iter()
        .filter(|rule| {
            host == rule.host
                || (host.len() > rule.host.len()
                    && host.ends_with(rule.host)
                    && host.as_bytes()[host.len() - rule.host.len() - 1] == b'.')
        })
        .collect()
}

fn http_target(candidate: &str) -> Option<String> {
    let parsed = Url::parse(candidate).ok()?;
    matches!(parsed.scheme(), "http" | "https").then(|| parsed.into())
}

fn query_param(url: &Url, key: &str) -> Option<String> {
    url.query_pairs()
        .find(|(k, v)| k == key && !v.is_empty())
        .map(|(_, v)| v.into_owned())
}

/// Decodes Google, Bing, and DuckDuckGo redirect wrappers so "Mark site as AI" records the real destination site.
pub(crate) fn unwrap_url(raw_url: &str) -> String {
    let Ok(parsed) = Url::parse(raw_url) else {
        return raw_url.to_owned();
    };
    if !matches!(parsed.scheme(), "http" | "https") {
        return raw_url.to_owned();
    }
    let host = parsed
        .host_str()
        .unwrap_or("")
        .to_ascii_lowercase()
        .trim_end_matches('.')
        .to_owned();

    if is_google_host(&host) || test_search_engine_matches(&host, "google") {
        if parsed.path() == "/url"
            && let Some(param) = query_param(&parsed, "q").or_else(|| query_param(&parsed, "url"))
            && let Some(target) = http_target(&param)
        {
            return target;
        }
        if parsed.path() == "/imgres"
            && let Some(param) =
                query_param(&parsed, "imgrefurl").or_else(|| query_param(&parsed, "imgurl"))
            && let Some(target) = http_target(&param)
        {
            return target;
        }
    }

    if is_bing_host(&host) || test_search_engine_matches(&host, "bing") {
        if parsed.path().starts_with("/ck/a")
            && let Some(val) = query_param(&parsed, "u")
            && let Some(encoded) = val.strip_prefix("a1")
            && !encoded.is_empty()
        {
            let b64 = encoded.replace('-', "+").replace('_', "/");
            let b64 = b64.trim_end_matches('=');
            if let Ok(bytes) = STANDARD_NO_PAD.decode(b64)
                && let Ok(decoded) = String::from_utf8(bytes)
                && let Some(target) = http_target(&decoded)
            {
                return target;
            }
        }
        if parsed.path().starts_with("/images/")
            && let Some(param) =
                query_param(&parsed, "mediaurl").or_else(|| query_param(&parsed, "imgurl"))
            && let Some(target) = http_target(&param)
        {
            return target;
        }
    }

    if is_ddg_host(&host) || test_search_engine_matches(&host, "ddg") {
        if matches!(parsed.path(), "/l/" | "/l")
            && let Some(param) = query_param(&parsed, "uddg")
            && let Some(target) = http_target(&param)
        {
            return target;
        }
    }

    parsed.into()
}

#[derive(Serialize)]
#[serde(rename_all = "camelCase")]
struct DocumentPolicy<'a> {
    enabled: bool,
    search: Option<&'static str>,
    built_in: Option<&'static [String]>,
    user_sites: Option<&'a [String]>,
    platforms: Vec<&'static PlatformRule>,
    images: bool,
}

pub(crate) fn policy_json_for_document(
    frame_url: &str,
    top_url: &str,
    enabled: bool,
    user_sites: &[String],
) -> Option<String> {
    if !enabled || host_of(frame_url).is_none() || host_of(top_url).is_none() {
        return None;
    }
    let search = search_engine_of(frame_url);
    let policy = DocumentPolicy {
        enabled: true,
        search,
        built_in: search.map(|_| built_in_sites()),
        user_sites: search.map(|_| user_sites),
        platforms: platforms_for(frame_url),
        images: true,
    };
    serde_json::to_string(&policy).ok()
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;

    static TEST_LOCK: Mutex<()> = Mutex::new(());

    #[test]
    fn built_in_sites_parses_1648_entries() {
        let list = built_in_sites();
        assert_eq!(list.len(), 1648);
        assert!(list.iter().any(|s| s == "play.ht"));
        assert!(list.iter().any(|s| s == "udio.com"));
        assert!(list.iter().any(|s| s == "civitai.com"));
        assert!(list.iter().any(|s| s == "adobe.com/products/firefly"));
        assert!(list.iter().all(|s| {
            !s.is_empty() && s == &s.to_lowercase() && !s.starts_with('!') && !s.starts_with('.')
        }));
    }

    #[test]
    fn search_engine_detection_matches_expected_hosts() {
        let _guard = TEST_LOCK.lock().unwrap();
        clear_test_hosts();
        assert_eq!(search_engine_of("https://www.google.com/search?q=cat"), Some("google"));
        assert_eq!(search_engine_of("https://google.co.uk/search?q=cat"), Some("google"));
        assert_eq!(search_engine_of("https://www.google.com.au/search?q=cat"), Some("google"));
        assert_eq!(search_engine_of("https://www.bing.com/images/search?q=cat"), Some("bing"));
        assert_eq!(search_engine_of("https://noai.duckduckgo.com/?q=cat"), Some("ddg"));
        assert_eq!(search_engine_of("https://duckduckgo.com/?q=cat"), Some("ddg"));
        assert_eq!(search_engine_of("https://notgoogle.com/search?q=cat"), None);
        assert_eq!(search_engine_of("https://sub.bing.com/search?q=cat"), None);
        assert_eq!(search_engine_of("about:settings"), None);
    }

    #[test]
    fn unwrap_url_decodes_search_wrappers() {
        let _guard = TEST_LOCK.lock().unwrap();
        clear_test_hosts();
        assert_eq!(
            unwrap_url("https://www.google.com/url?q=https%3A%2F%2Fcivitai.com%2Fmodels&sa=U"),
            "https://civitai.com/models"
        );
        assert_eq!(
            unwrap_url("https://www.google.com/imgres?imgurl=https://cdn.example/a.jpg&imgrefurl=https%3A%2F%2Flexica.art%2Fprompt"),
            "https://lexica.art/prompt"
        );
        let b64 = base64::engine::general_purpose::URL_SAFE_NO_PAD
            .encode("https://midjourney.com/showcase");
        assert_eq!(
            unwrap_url(&format!("https://www.bing.com/ck/a?!&&u=a1{b64}&ntb=1")),
            "https://midjourney.com/showcase"
        );
        assert_eq!(
            unwrap_url("https://www.bing.com/images/search?view=detailV2&mediaurl=https%3A%2F%2Fcivitai.com%2Fa.png"),
            "https://civitai.com/a.png"
        );
        assert_eq!(
            unwrap_url("https://duckduckgo.com/l/?uddg=https%3A%2F%2Fopenart.ai%2Fhome"),
            "https://openart.ai/home"
        );
        assert_eq!(
            unwrap_url("https://www.google.com/url?q=javascript%3Aalert(1)"),
            "https://www.google.com/url?q=javascript%3Aalert(1)"
        );
        assert_eq!(unwrap_url("https://example.com/plain"), "https://example.com/plain");
    }

    #[test]
    fn policy_only_includes_site_lists_on_search_hosts() {
        let _guard = TEST_LOCK.lock().unwrap();
        clear_test_hosts();
        let user_sites = vec!["example.ai".to_owned()];
        assert_eq!(
            policy_json_for_document(
                "https://www.google.com/search?q=cat",
                "https://www.google.com/search?q=cat",
                false,
                &user_sites,
            ),
            None
        );
        assert_eq!(
            policy_json_for_document("about:settings", "about:settings", true, &user_sites),
            None
        );

        let search_json = policy_json_for_document(
            "https://www.google.com/search?q=cat&udm=2",
            "https://www.google.com/search?q=cat&udm=2",
            true,
            &user_sites,
        )
        .unwrap();
        let search_val: serde_json::Value = serde_json::from_str(&search_json).unwrap();
        assert_eq!(search_val["search"], "google");
        assert_eq!(search_val["builtIn"].as_array().unwrap().len(), 1648);
        assert_eq!(search_val["userSites"], serde_json::json!(["example.ai"]));
        assert_eq!(search_val["platforms"], serde_json::json!([]));
        assert_eq!(search_val["images"], true);

        let pixiv_json = policy_json_for_document(
            "https://www.pixiv.net/en/artworks/153289822",
            "https://www.pixiv.net/en/artworks/153289822",
            true,
            &user_sites,
        )
        .unwrap();
        let pixiv_val: serde_json::Value = serde_json::from_str(&pixiv_json).unwrap();
        assert!(pixiv_val["search"].is_null());
        assert!(pixiv_val["builtIn"].is_null());
        assert!(pixiv_val["userSites"].is_null());
        assert_eq!(pixiv_val["platforms"].as_array().unwrap().len(), 2);
        assert_eq!(pixiv_val["images"], true);
    }
}
