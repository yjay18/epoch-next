/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local command arguments stay in the edit. The picker receives indices into
//! a native snapshot, never destinations to execute from a page or a title.

use super::{BarResolution, MAX_INPUT_BYTES};
use serde::Deserialize;
use serde_json::{Value, json};

struct Scope {
    name: &'static str,
    title: &'static str,
    private: bool,
}

const MODES: [Scope; 5] = [
    Scope {
        name: "tabs",
        title: "Find open tabs",
        private: true,
    },
    Scope {
        name: "split",
        title: "Choose a tab to split with",
        private: true,
    },
    Scope {
        name: "space",
        title: "Switch to a saved space",
        private: false,
    },
    Scope {
        name: "history",
        title: "Find a page in history",
        private: false,
    },
    Scope {
        name: "bookmarks",
        title: "Find a bookmark",
        private: false,
    },
];

fn scope(name: &str) -> Option<&'static Scope> {
    let name = if name.eq_ignore_ascii_case("spaces") {
        "space"
    } else {
        name
    };
    MODES.iter().find(|s| s.name.eq_ignore_ascii_case(name))
}

fn argument(input: &str) -> Option<(&'static Scope, &str)> {
    let (word, body) = input.trim().strip_prefix('/')?.split_once(char::is_whitespace)?;
    Some((scope(word)?, body.trim()))
}

// Keep /spaces as a literal search so a name such as "New York" can
// always be selected, even when its first word is also a verb.
fn editor<'a>(input: &str, query: &'a str) -> Option<(&'static str, &'a str, &'static str)> {
    let command = input.split_whitespace().next()?;
    if !command.eq_ignore_ascii_case("/space") {
        return None;
    }
    let (verb, name) = query.split_once(char::is_whitespace).unwrap_or((query, ""));
    if verb.eq_ignore_ascii_case("new") {
        Some(("new", name.trim(), "Create a blank Space"))
    } else if verb.eq_ignore_ascii_case("rename") {
        Some(("rename", name.trim(), "Rename this Space"))
    } else {
        None
    }
}

pub(super) fn command(input: &str) -> Option<&'static str> {
    let (mode, _) = argument(input)?;
    super::SLASH_COMMANDS
        .iter()
        .find(|(cmd, _, _)| &cmd[1..] == if mode.name == "space" { "spaces" } else { mode.name })
        .map(|(command, _, _)| *command)
}

pub(super) fn allowed_in_private(input: &str) -> bool {
    argument(input).is_none_or(|(mode, _)| mode.private)
}

pub(super) fn resolve(input: &str) -> Option<BarResolution> {
    let (s, query) = argument(input)?;
    Some(BarResolution {
        url: format!("about:epoch?action=lookup.{}", s.name),
        title: editor(input, query).map_or(s.title, |(_, _, title)| title).to_owned(),
    })
}

pub(super) fn suggestions(input: &str, private: bool, count: usize) -> Option<Value> {
    let (s, _) = argument(input)?;
    if count == 0 || input.len() > MAX_INPUT_BYTES || (private && !s.private) {
        return Some(json!([]));
    }
    let item = resolve(input)?;
    Some(json!([{"command":format!("/{}",s.name),"title":item.title,"url":item.url,"exact":true,"draft":true}]))
}

fn request(data: &Value) -> Option<Value> {
    let text = data["input"].as_str()?;
    let (mode, query) = argument(text)?;
    if data["private"].as_bool()? && !mode.private {
        return Some(json!({"error":"Use a regular window to search this library."}));
    }
    if text.len() > MAX_INPUT_BYTES || query.encode_utf16().count() > 256 || query.chars().any(char::is_control) {
        return Some(json!({"error":"Try a shorter search of up to 256 characters."}));
    }
    if let Some((action, name, title)) = editor(text, query) {
        return Some(json!({"scope":"space","edit":action,"title":title,"query":name}));
    }
    Some(json!({"scope":mode.name,"title":mode.title,"query":query}))
}

#[derive(Deserialize)]
struct Item {
    title: String,
    detail: String,
    #[serde(default)]
    number: usize,
    #[serde(default)]
    recent: u64,
}

#[derive(Deserialize)]
struct Query {
    scope: String,
    private: bool,
    query: String,
    items: Vec<Item>,
}

fn score(item: &Item, term: &str, pieces: &[&str], local: bool) -> Option<u32> {
    if term.is_empty() {
        return Some(0);
    }
    let title = item.title.to_lowercase();
    if title == term {
        return Some(0);
    }
    if title.starts_with(term) {
        return Some(1);
    }
    if title.split_whitespace().any(|word| word == term) {
        return Some(2);
    }
    if title.contains(term) {
        return Some(3);
    }
    if pieces.iter().all(|word| title.contains(word)) {
        return Some(4);
    }
    let detail = item.detail.to_lowercase();
    if pieces.iter().all(|word| title.contains(word) || detail.contains(word)) {
        return Some(5);
    }
    // The History/Bookmarks services and Spaces can match a normalized
    // address or a child page that is deliberately absent from the subtitle.
    (!local).then_some(6)
}

fn rank(q: Query) -> Option<Value> {
    let mode = scope(&q.scope)?;
    if (q.private && !mode.private) || q.items.len() > 2048 || q.query.encode_utf16().count() > 256 {
        return None;
    }
    let local = matches!(mode.name, "tabs" | "split");
    let term = q.query.trim().to_lowercase();
    let number = local.then(|| term.strip_prefix('#')?.parse::<usize>().ok()).flatten();
    let pieces: Vec<_> = term.split_whitespace().collect();
    let mut ranked = Vec::new();
    for (i, item) in q.items.iter().enumerate() {
        let rank = if let Some(number) = number {
            (number > 0 && item.number == number).then_some(0)
        } else {
            score(item, &term, &pieces, local)
        };
        if let Some(rank) = rank {
            ranked.push((rank, std::cmp::Reverse(item.recent), i));
        }
    }
    ranked.sort_unstable();
    let select = if number.is_some() || mode.name == "split" {
        !term.is_empty() && ranked.len() == 1
    } else {
        mode.name == "space"
            && ranked.first().is_some_and(|r| r.0 == 0)
            && !term.is_empty()
            && ranked.get(1).is_none_or(|r| r.0 != 0)
    };
    let top: Vec<_> = ranked.iter().take(60).map(|row| row.2).collect();
    Some(json!({"rows":top,"count":ranked.len(),"select":select}))
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 4 * 1024 * 1024 {
        return None;
    }
    match method {
        "request" => request(&serde_json::from_str(data).ok()?),
        "rank" => rank(serde_json::from_str(data).ok()?),
        _ => None,
    }
    .map(|result| result.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::bar;

    #[test]
    fn arguments_never_become_destinations_or_remote_search_suggestions() {
        for (command, dest, allow) in [
            ("Tabs", "tabs", true),
            ("SPLIT", "split", true),
            ("space", "space", false),
            ("spaces", "space", false),
            ("history", "history", false),
            ("bookmarks", "bookmarks", false),
        ] {
            let input = format!("/{command} 税? topic/path#3");
            let address = bar::resolve(&input, &[], false).unwrap();
            assert_eq!(address.url, format!("about:epoch?action=lookup.{dest}"));
            let suggestions = bar::suggestions(&input, false, false, 8).unwrap();
            assert_eq!(suggestions[0]["draft"], true);
            assert!(!suggestions.to_string().contains("topic"));
            let req = request(&json!({"input":input,"private":true})).unwrap();
            assert_eq!(req["error"].is_null(), allow);
            assert_eq!(
                bar::suggestions(&input, true, false, 8)
                    .unwrap()
                    .as_array()
                    .unwrap()
                    .len(),
                usize::from(allow)
            );
            let long = format!("/{command} {}", "m".repeat(6100));
            assert_eq!(resolve(&long).unwrap().url, address.url);
            assert!(request(&json!({"private":false,"input":long})).unwrap()["error"].is_string());
        }
        assert!(resolve("/tabs").is_none());
        assert!(resolve("/tabs/file").is_none());
        assert!(resolve("/splitter help").is_none());
    }

    fn result(mode: &str, text: &str) -> Value {
        let input = json!({"scope":mode,"private":false,"query":text,"items":[
            {"title":"Weather on the coast","detail":"Aveiro · journal","number":2,"recent":1},
            {"title":"The Coast","detail":"Faro · sunset","number":4,"recent":2},
            {"title":"The Coasters","detail":"Songs","number":8,"recent":12},
            {"title":"The Coast","detail":"Lisbon","number":15,"recent":7}
        ]});
        rank(serde_json::from_value(input).unwrap()).unwrap()
    }

    #[test]
    fn singular_space_verbs_prepare_review_while_plural_names_remain_literal() {
        let parse = |input: &str| request(&json!({"input":input,"private":false})).unwrap();
        assert_eq!(parse("/space new Azores coast")["query"], "Azores coast");
        assert_eq!(parse("/space ReName  Design   Notes")["edit"], "rename");
        assert_eq!(parse("/space new")["query"], "");
        assert_eq!(parse("/spaces New York")["query"], "New York");
        assert!(parse("/spaces New York")["edit"].is_null());
        assert!(parse("/tabs rename draft")["edit"].is_null());
        assert!(request(&json!({"input":"/space new Trip","private":true})).unwrap()["error"].is_string());
        let rows = bar::suggestions("/space new Azores coast", false, false, 4).unwrap();
        assert_eq!(rows[0]["title"], "Create a blank Space");
        assert!(!rows.to_string().contains("Azores coast"));
    }

    #[test]
    fn exact_number_is_unambiguous_and_duplicates_remain_visible() {
        assert_eq!(result("tabs", "coast")["rows"], json!([3, 1, 0, 2]));
        assert_eq!(result("tabs", "coast")["select"], false);
        assert_eq!(result("tabs", "#4")["rows"], json!([1]));
        assert_eq!(result("tabs", "#4")["select"], true);
        assert_eq!(result("tabs", "#1")["count"], 0);
        assert_eq!(result("tabs", "aveiro coast")["rows"], json!([0]));
        assert_eq!(result("split", "coast sunset")["select"], true);
        assert_eq!(result("split", "coast")["select"], false);
        assert_eq!(result("space", "the coast")["select"], false);
        assert_eq!(result("space", "THE COASTERS")["select"], true);
        assert_eq!(result("space", "The")["select"], false);
        assert_eq!(result("history", "No exact title")["select"], false);
    }
}
