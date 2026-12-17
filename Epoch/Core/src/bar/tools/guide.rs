/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The field guide sees the compiled vocabulary only. It never consults a
//! user's history, dashboards, settings, pinned commands or Chat state and
//! cannot perform a command. Private mode comes from the WebUI owner.
use super::{INDEX, description, rank, regular_window_only, shortcut};
use crate::platform::Platform;
use serde::Deserialize;
use serde_json::json;

#[derive(Deserialize)]
struct Search {
    private: bool,
    #[serde(default)]
    query: String,
    #[serde(default)]
    section: String,
}

fn chapter(name: &'static str) -> &'static str {
    match name {
        "Workspace" => "Create",
        "Page" => "Browser",
        s => s,
    }
}

fn example(command: &str) -> &'static str {
    match command {
        "/spaces" => "/space new Field notes",
        "/profiles" => "/profile new Studio",
        "/tabs" => "/tabs #4",
        "/recall" => "/recall where did I read about kelp?",
        "/split" => "/split weather",
        "/ask" => "/ask What are the main findings?",
        "/do" => "/do Compare summer opening hours",
        "/ghosts" => "/ghosts https://example.com opening hours",
        "/dash" => "/dash new Reading desk",
        "/watch" => "/watch Water level",
        "/lab" => "/lab line sum Trips by Month",
        "/visualizer" => "/viz pip vinyl",
        "/volume" => "/volume 35%",
        "/bookmarks" => "/bookmarks recipes",
        "/history" => "/history lighthouse",
        _ => "",
    }
}

fn keys(platform: Platform, command: &str) -> String {
    let keys = match command {
        "/tools" => "Ctrl+K",
        "/print" => "Ctrl+P",
        "/copy link" => "Ctrl+Shift+C",
        "/visualizer" => "Ctrl+Alt+V",
        _ => shortcut(command),
    };
    if platform.is_macos() {
        keys.replace("Ctrl+", "Cmd+").replace("Alt+", "Option+")
    } else {
        keys.to_string()
    }
}

fn chord(raw: &str) -> String {
    raw.to_ascii_lowercase()
        .replace("++", "plus")
        .replace([' ', '+'], "")
        .replace('⌘', "cmd")
        .replace('⇧', "shift")
        .replace('⌥', "option")
}

// These are direct local destinations, never a URL from a search, a saved
// preference, or a command action. Most commands depend on the original tab.
fn link(route: &'static str) -> &'static str {
    match route {
        "about:epoch-settings" | "about:tour" | "about:spaces" | "about:compare" | "about:files"
        | "about:reading-list" | "about:dashboard" | "about:notes" | "about:draw" | "about:looks"
        | "about:research" | "about:chat" | "about:visualizer" | "about:passwords" => route,
        _ => "",
    }
}

#[cfg(test)]
pub(crate) fn answer(data: &str) -> Option<String> {
    answer_for(Platform::current(), data)
}

pub(crate) fn answer_for(platform: Platform, data: &str) -> Option<String> {
    if data.len() > 4096 {
        return None;
    }
    let input: Search = serde_json::from_str(data).ok()?;
    if input.query.chars().count() > 160 || input.query.chars().any(char::is_control) {
        return None;
    }
    let query = input.query.trim().trim_start_matches('/').trim().to_lowercase();
    let chord_query = chord(&query);
    let by_keys = ["cmd", "ctrl"].iter().any(|key| chord_query.starts_with(key));
    let mut groups = Vec::<(&str, usize)>::new();
    let mut found = Vec::new();
    let mut total = 0;
    for item in INDEX.iter() {
        let (command, route, _) = item.action;
        if !platform.command_visible(route) || (input.private && regular_window_only(route)) {
            continue;
        }
        let (section, _) = description(command);
        let section = chapter(section);
        total += 1;
        if let Some((_, n)) = groups.iter_mut().find(|(s, _)| *s == section) {
            *n += 1;
        } else {
            groups.push((section, 1));
        }
        if !input.section.is_empty() && input.section != section {
            continue;
        }
        let mut sample = example(command);
        if input.private && !sample.is_empty() && !super::super::lookup::allowed_in_private(sample) {
            sample = "";
        }
        let weight = if by_keys && chord(&keys(platform, command)).starts_with(&chord_query) {
            Some(0)
        } else {
            rank(item, &query).or_else(|| (!sample.is_empty() && sample.to_lowercase().contains(&query)).then_some(4))
        };
        if let Some(weight) = weight {
            found.push((weight, item, section, sample));
        }
    }
    found.sort_unstable_by_key(|&(score, item, ..)| (score, item.action.0));
    groups.sort_by_key(|&(group, _)| group);
    let rows = found
        .into_iter()
        .map(|(_, item, section, sample)| {
            let (command, route, title) = item.action;
            let (_, hint) = description(command);
            let aliases: Vec<_> = item.aliases.iter().skip(1).map(|name| format!("/{name}")).collect();
            json!({"command":command, "title":title, "section":section, "hint":hint, "example":sample,
            "shortcut":keys(platform, command), "aliases":aliases, "url":link(route)})
        })
        .collect::<Vec<_>>();
    Some(
        json!({
            "rows":rows, "total":total, "groups":groups, "private":input.private,
            "modifier":platform.shortcut_modifier()
        })
        .to_string(),
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::bar::{SLASH_COMMANDS, default_site_keywords, resolve};
    use serde_json::Value;

    fn entries(private: bool, q: &str, section: &str) -> Value {
        let raw = answer(&json!({"query":q,"section":section,"private":private}).to_string()).unwrap();
        serde_json::from_str(&raw).unwrap()
    }

    #[test]
    fn one_reference_entry_per_route_includes_every_compiled_spelling() {
        let platform = Platform::current();
        let all = entries(false, "", "");
        let rows = all["rows"].as_array().unwrap();
        let expected_routes = INDEX.iter().filter(|item| platform.command_visible(item.action.1)).count();
        assert_eq!(rows.len(), expected_routes);
        let defaults = default_site_keywords();
        let mut total = 0;
        for row in rows {
            let cmd = row["command"].as_str().unwrap();
            assert!(!row["hint"].as_str().unwrap().is_empty(), "{cmd}");
            let entry = resolve(cmd, &defaults, true).unwrap();
            assert!(row["url"] == "" || (row["url"] == entry.url && !entry.url.contains('?')));
            let aliases = row["aliases"].as_array().unwrap();
            total += 1 + aliases.len();
            for alias in aliases {
                assert_eq!(
                    resolve(alias.as_str().unwrap(), &defaults, true).unwrap().url,
                    entry.url
                );
            }
            if let Some(text) = row["example"].as_str().filter(|s| !s.is_empty()) {
                assert_eq!(super::super::with_arguments(text), Some(cmd));
            }
        }
        let expected_commands = SLASH_COMMANDS.iter().filter(|&&(_, url, _)| platform.command_visible(url)).count();
        assert_eq!(total, expected_commands);
    }

    #[test]
    fn guide_has_no_dispatch_or_private_profile_candidates() {
        let platform = Platform::current();
        let normal = entries(false, "/ViZ", "");
        assert_eq!(normal["rows"][0]["command"], "/visualizer");
        assert_eq!(entries(false, "free memory", "Tabs")["rows"][0]["command"], "/sleep");
        assert_eq!(entries(false, "vinyl", "")["rows"][0]["command"], "/visualizer");
        assert_eq!(entries(false, "MUTE", "Read")["rows"], json!([]));
        assert_eq!(entries(false, "/help", "")["rows"][0]["command"], "/guide");
        let key = if cfg!(target_os = "macos") { "cmd K" } else { "ctrl K" };
        assert_eq!(entries(false, key, "")["rows"][0]["command"], "/tools");
        assert_eq!(entries(false, &keys(platform, "/zoom in"), "")["rows"][0]["command"], "/zoom in");
        #[cfg(target_os = "macos")]
        assert_eq!(entries(false, "⌘⇧C", "")["rows"][0]["command"], "/copy link");
        let private = entries(true, "", "");
        for row in private["rows"].as_array().unwrap() {
            let route = SLASH_COMMANDS
                .iter()
                .find(|&&(cmd, ..)| cmd == row["command"])
                .unwrap()
                .1;
            assert!(!regular_window_only(route));
        }
        assert!(private["total"].as_u64() < normal["total"].as_u64());
        assert_eq!(entries(true, "Chat", "")["rows"], json!([]));
        assert!(answer("{}").is_none());
        assert!(answer(&json!({"private":false,"query":"a".repeat(161)}).to_string()).is_none());
        assert!(answer(&json!({"private":true,"query":"\n"}).to_string()).is_none());
    }
}
