/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! A link preview belongs to the selected source view. It never has a
//! separate profile, lists of recent previews, or a saved navigation key.
use serde::Deserialize;
use serde_json::{Value, json};
use url::Url;

#[derive(Deserialize)]
struct Preview<'a> {
    owner: u64,
    active: u64,
    private: bool,
    #[serde(rename = "viewPrivate")]
    view_private: bool,
    source: &'a str,
    target: &'a str,
    #[serde(default)]
    title: String,
    #[serde(default)]
    visiting: bool,
    #[serde(default)]
    loading: bool,
}

fn address(raw: &str) -> Option<Url> {
    if raw.len() > 8192 || raw.trim() != raw || raw.chars().any(char::is_control) {
        return None;
    }
    let url = Url::parse(raw).ok()?;
    (matches!(url.scheme(), "http" | "https")
        && url.has_host()
        && url.username().is_empty()
        && url.password().is_none()
        && raw
            .get(..url.scheme().len() + 3)?
            .eq_ignore_ascii_case(&format!("{}://", url.scheme())))
    .then_some(url)
}

pub(crate) fn describe(data: &str) -> Option<Value> {
    let p: Preview<'_> = serde_json::from_str(data).ok()?;
    if p.owner == 0 || p.owner != p.active || p.private != p.view_private {
        return None;
    }
    let source = address(p.source)?;
    let target = address(p.target)?;
    let origin = target.origin().ascii_serialization();
    let title = crate::page_context::display_text(&p.title, 160);
    // Display the canonical host rather than page-supplied text as the
    // identity. Never put path, query, user information or fragment in it.
    Some(json!({
        "origin":origin, "private":p.private,
        "external":target.origin() != source.origin(),
        "title":title, "ready":p.visiting && !p.loading,
    }))
}

#[cfg(test)]
mod tests {
    use super::*;

    fn link() -> Value {
        json!({"owner":1u64<<54,"active":1u64<<54,"private":false,"viewPrivate":false,
          "source":"https://harbour.example:443/news?id=unshown",
          "target":"https://harbour.example/guide?local=unshown#unshown",
          "title":"  Coast\n\u{202e}guide  "})
    }

    #[test]
    fn only_a_committed_page_in_the_owning_view_can_be_promoted() {
        let mut p = link();
        let card = describe(&p.to_string()).unwrap();
        assert_eq!(card["origin"], "https://harbour.example");
        assert_eq!(card["title"], "Coast guide");
        assert_eq!(card["external"], false);
        assert_eq!(card["ready"], false);
        assert!(!card.to_string().contains("unshown"));
        p["visiting"] = json!(true);
        assert_eq!(describe(&p.to_string()).unwrap()["ready"], true);
        p["loading"] = json!(true);
        assert_eq!(describe(&p.to_string()).unwrap()["ready"], false);
        p["active"] = json!((1u64 << 54) + 1);
        assert!(describe(&p.to_string()).is_none());
    }

    #[test]
    fn ordinary_and_private_views_never_cross_and_origin_is_unambiguous() {
        let mut p = link();
        p["viewPrivate"] = json!(true);
        assert!(describe(&p.to_string()).is_none());
        p["private"] = json!(true);
        p["target"] = json!("http://café.example:8787/path");
        let card = describe(&p.to_string()).unwrap();
        assert_eq!(card["origin"], "http://xn--caf-dma.example:8787");
        assert_eq!(card["private"], true);
        assert_eq!(card["external"], true);
        p["target"] = json!("https://[::1]:8000/#frag");
        assert_eq!(describe(&p.to_string()).unwrap()["origin"], "https://[::1]:8000");
    }

    #[test]
    fn both_ends_must_be_normal_web_addresses() {
        for bad in [
            "about:chat",
            "file:///page",
            "blob:https://example.com/abc",
            "javascript:void(0)",
            "data:text/html,test",
            "https://user:pass@news.example/",
            "https:invalid",
            " https://news.example/",
        ] {
            for field in ["source", "target"] {
                let mut p = link();
                p[field] = json!(bad);
                assert!(describe(&p.to_string()).is_none(), "{field} {bad}");
            }
        }
        let mut p = link();
        p["target"] = json!(format!("https://example.test/{}", "a".repeat(8192)));
        assert!(describe(&p.to_string()).is_none());
    }
}
