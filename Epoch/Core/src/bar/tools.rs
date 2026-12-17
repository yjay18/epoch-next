/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One command inventory for the address field and the native tools window.
//! Only deliberate favorites are written. Searches, drafts, tab titles and
//! command history are neither persisted nor sent to a suggestions service.

use super::{SLASH_COMMANDS, regular_window_only};
use crate::platform::Platform;
use crate::storage::{Store, read_bytes};
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use std::sync::LazyLock;

pub(crate) mod guide;

const FAVORITES: &str = "favorite-tools.json";
const MAX_PINS: usize = 6;
const MAX_INPUT: usize = 2048;

#[derive(Deserialize)]
struct Request {
    private: bool,
    page: bool,
    muted: bool,
    pinned: bool,
    paired: bool,
    tabs: usize,
    #[serde(default)]
    query: String,
    #[serde(default)]
    section: String,
    #[serde(default)]
    command: String,
    #[serde(default)]
    slot: usize,
}

#[derive(Default)]
pub(crate) struct Tools {
    favorites: Option<Vec<String>>,
}

type Action = (&'static str, &'static str, &'static str);

struct Entry {
    action: Action,
    aliases: Vec<&'static str>,
    lower_title: String,
    search: String,
}

// Compile only the fixed, public vocabulary. No tab or profile state enters
// this cache, so it remains valid on profile switches.
static INDEX: LazyLock<Vec<Entry>> = LazyLock::new(|| {
    let mut seen = HashSet::new();
    SLASH_COMMANDS
        .iter()
        .copied()
        .filter(|(_, url, _)| seen.insert(*url))
        .map(|action @ (name, url, title)| {
            let aliases = SLASH_COMMANDS
                .iter()
                .filter(|(_, route, _)| *route == url)
                .map(|(command, _, _)| &command[1..])
                .collect::<Vec<_>>();
            let (section, hint) = description(name);
            let lower_title = title.to_lowercase();
            let search = format!("{title} {} {hint} {section}", aliases.join(" ")).to_lowercase();
            Entry {
                action,
                aliases,
                lower_title,
                search,
            }
        })
        .collect()
});

fn listed(platform: Platform, chat: bool, private: bool, url: &str) -> bool {
    platform.command_visible(url)
        && (!private || !regular_window_only(url))
        && (chat || !super::requires_chat(url))
        && url != "about:epoch?action=tools"
}

fn commands() -> impl Iterator<Item = Action> {
    INDEX.iter().map(|row| row.action)
}

fn unavailable(q: &Request, name: &str) -> Option<&'static str> {
    match name {
        "/read aloud" | "/reader" | "/reading save" | "/ask" | "/tldr" | "/outline" | "/copy link" | "/eyedropper" | "/ruler" | "/ocr" | "/dictate" | "/tile" | "/pip" | "/fill" | "/electron" | "/captions" | "/capture" | "/watch" | "/block" | "/site" | "/translate" if !q.page => {
            Some("Open a regular web page first")
        }
        "/pin" if q.pinned => Some("This tab is already pinned"),
        "/snooze" if !q.page => Some("Open a regular web page first"),
        "/snooze" if q.pinned => Some("Unpin this tab first"),
        "/snooze" if q.paired => Some("Leave the current split first"),
        "/unpin" if !q.pinned => Some("This tab is not pinned"),
        "/close" | "/group" if q.pinned => Some("Unpin this tab first"),
        "/mute" if q.muted => Some("This tab is already muted"),
        "/unmute" if !q.muted => Some("This tab is playing at its normal level"),
        "/swap" | "/unsplit" | "/other" if !q.paired => Some("Split two tabs first"),
        "/split" if q.paired => Some("Leave the current split first"),
        "/split" | "/next tab" | "/previous tab" | "/sleep" | "/duplicates" | "/close right" | "/close others" | "/move window" if q.tabs < 2 => {
            Some("Open a second tab first")
        }
        _ => None,
    }
}

fn description(name: &str) -> (&'static str, &'static str) {
    match name {
        "/spaces" => ("Tabs", "Save a window and restore tabs as you need them"),
        "/tabs" => ("Tabs", "Find a tab in this window"),
        "/group" => ("Tabs", "Name a group and choose its color"),
        "/ungroup" => ("Tabs", "Keep the tabs and remove their group"),
        "/organize" => ("Tabs", "Bring tabs from the same site together"),
        "/expand groups" => ("Tabs", "Reveal tabs in collapsed groups"),
        "/sleep" => ("Tabs", "Free memory by unloading selected background tabs"),
        "/snooze" => ("Tabs", "Close a page and bring it back at a chosen time"),
        "/snoozed" => ("Tabs", "Bring a tab back now, change its time or cancel a reminder"),
        "/duplicates" => ("Tabs", "Find extra copies and choose which ones to sleep"),
        "/split" => ("Tabs", "View two web pages side by side"),
        "/swap" => ("Tabs", "Move the left page to the right"),
        "/other" => ("Tabs", "Switch focus to the opposite split pane"),
        "/unsplit" => ("Tabs", "Return to a single page and keep both tabs"),
        "/pin" => ("Tabs", "Keep this tab at the start of the strip"),
        "/unpin" => ("Tabs", "Return this tab to the regular strip"),
        "/duplicate" => ("Tabs", "Open another copy in this window"),
        "/reopen" => ("Tabs", "Restore the most recently closed tab, set of tabs or window"),
        "/next tab" => ("Tabs", "Switch to the tab on the right"),
        "/previous tab" => ("Tabs", "Switch to the tab on the left"),
        "/sidebar" => ("Tabs", "Move tabs between the top and the side"),
        "/new tab" => ("Tabs", "Open Home in a new tab"),
        "/new window" => ("Tabs", "Open another browser window"),
        "/incognito" => ("Tabs", "Browse separately in a private window"),
        "/temporary" => ("Tabs", "Open a fresh private session with separate cookies and site storage"),
        "/profiles" => ("Tabs", "Switch identities or create a profile with separate browsing data"),
        "/files" => ("Workspace", "Import a local file or edit text and tables"),
        "/lab" => ("Workspace", "Calculate totals and averages or pin charts to a dashboard"),
        "/close" => ("Tabs", "Close the current tab"),
        "/close others" => ("Tabs", "Review other tabs and keep this split and pinned tabs"),
        "/close right" => ("Tabs", "Review tabs to the right of this tab or split"),
        "/move window" => ("Tabs", "Move the current tab or split into a new window"),
        "/compare" => ("Read", "Put excerpts from up to four open tabs side by side"),
        "/watch" => ("Read", "Follow a number or short text on an open page"),
        "/do" => ("Read", "Build a brief from tabs and public web links"),
        "/ghosts" => ("Read", "Review steps and explore public pages in a separate session"),
        "/agents" => ("Chat", "Connect a local MCP client to an isolated Ghost tab"),
        "/pause" => ("Read", "Cancel pending actions and keep the task page"),
        "/take over" => ("Read", "Interact with the live task page yourself"),
        "/routines" => ("Read", "Repeat a brief and see which passages changed"),
        "/recall" => ("Read", "Search open tabs, history, notes and saved text"),
        "/reading" => ("Read", "Browse saved articles offline"),
        "/highlights" => ("Read", "Revisit passages you marked in Reader"),
        "/reading save" => ("Read", "Keep an offline copy of this article"),
        "/reader" => ("Read", "Read the article without surrounding clutter"),
        "/read aloud" => ("Read", "Listen to the current page with a system voice"),
        "/listen" => ("Read", "Play unread articles from your reading list"),
        "/outline" => ("Read", "Browse headings and return to your place"),
        "/trail" => ("Read", "Revisit earlier paths through this tab"),
        "/notes" => ("Create", "Write, link and organize documents"),
        "/notes panel" => ("Create", "Keep notes beside the current page"),
        "/draw" => ("Create", "Sketch and connect ideas on a canvas"),
        "/dictate" => ("Create", "Speak into the focused text field on this page"),
        "/collect" => ("Create", "Save this window’s links to Notes"),
        "/dash" => ("Create", "Tasks, focus timers, quick links and recent work"),
        "/focus" => ("Create", "Open the focus timer, quiet notifications and pause sites"),
        "/new doc" => ("Create", "Write in a new blank note"),
        "/inbox" => ("Create", "Search saved selections, links and ideas"),
        "/capture" => ("Create", "Save this page’s title and link to the inbox"),
        "/work" => ("Create", "Open your Work board"),
        "/personal" => ("Create", "Open your Personal board"),
        "/studio" => ("Create", "Open your Studio board"),
        "/chat" => ("Chat", "Start a conversation or return to an earlier one"),
        "/ask" => ("Chat", "Review text from this page with a question"),
        "/tldr" => ("Chat", "Prepare a page summary for your approval"),
        "/panel" => ("Chat", "Keep a conversation beside the current page"),
        "/models" => ("Chat", "Choose a provider, key and model"),
        "/usage" => ("Chat", "Check requests, model costs and budgets"),
        "/memory" => ("Chat", "Choose personal details to share once"),
        "/visualizer" => ("Media", "Turn a playing tab into live visuals with timed lyrics"),
        "/print" => ("Page", "Preview this page and print a copy"),
        "/pdf" => ("Page", "Export an article or the full web page as PDF"),
        "/pip" => ("Media", "Choose a video to float above other windows"),
        "/fill" => ("Browser", "Sign in with a saved login"),
        "/passwords" => ("Browser", "View and remove saved passwords"),
        "/electron" => ("Browser", "Continue this page in Epoch Browser"),
        "/captions" => ("Media", "Follow subtitles from this tab or a local VTT or SRT file"),
        "/player" => ("Media", "Play, pause, skip or seek in a background tab"),
        "/mute" => ("Media", "Silence this tab without pausing playback"),
        "/unmute" => ("Media", "Restore the tab’s audio"),
        "/volume" => ("Media", "Adjust this tab without changing the system volume"),
        "/epoch" => ("Browser", "Customize Home, quiet launch and site keywords"),
        "/looks" => ("Browser", "Change theme, appearance and accent colors"),
        "/tour" => ("Browser", "Try commands, Reader and Compare with built-in examples"),
        "/guide" => ("Browser", "Search commands, shortcuts and examples in the field guide"),
        "/tools" => ("Browser", "Find a command and star it for quick access"),
        "/import" => ("Browser", "Review data from Epoch Browser before copying it"),
        "/settings" => ("Browser", "Appearance, search, privacy and permissions"),
        "/bookmarks" => ("Browser", "Find and organize saved links"),
        "/bookmark" => ("Browser", "Add or remove the current page"),
        "/history" => ("Browser", "Revisit pages by date or search term"),
        "/downloads" => ("Browser", "Check transfers and locate files"),
        "/home" => ("Browser", "Go to the start page"),
        "/start" => ("Browser", "Choose a design for your Home page"),
        "/site" => ("Browser", "Review permissions and content blocking for this site"),
        "/block" => ("Browser", "Switch content blocking for this site and reload"),
        "/fullscreen" => ("Browser", "Enter or leave full screen"),
        "/devtools" => ("Browser", "Inspect page source or manage Ladybird developer tools"),
        "/translate" => ("Browser", "Choose a translation language for this page"),
        "/open file" => ("Browser", "Choose a local file to open in the browser"),
        "/screenshot page" => ("Browser", "Save a full-length screenshot in Downloads"),
        "/reload" => ("Browser", "Request the current page again"),
        "/tasks" => ("Browser", "See which processes are using CPU and memory"),
        "/performance" => ("Browser", "Check memory and CPU, set an idle timer or a soft RAM limit"),
        "/copy link" => ("Browser", "Copy the current web address to the clipboard"),
        "/eyedropper" => ("Browser", "Sample a pixel, compare contrast and copy HEX, RGB or HSL"),
        "/ruler" => ("Browser", "Measure a region in CSS and device pixels"),
        "/ocr" => ("Browser", "Recognize text in a picture or page region on your Mac, then copy or save to Notes"),
        "/tile" => ("Browser", "Keep a live crop of this tab in a floating window"),
        "/present" => ("Browser", "Hide tabs, addresses and bookmarks while presenting a web page"),
        "/screenshot" => ("Browser", "Capture a selection, visible area or full page"),
        "/find" => ("Browser", "Search this page for text"),
        "/location" => ("Browser", "Focus the address bar"),
        "/zoom in" => ("Browser", "Make the page larger"),
        "/zoom out" => ("Browser", "Make the page smaller"),
        "/zoom reset" => ("Browser", "Reset the page zoom level"),
        _ => ("Browser", ""),
    }
}

fn shortcut(name: &str) -> &'static str {
    match name {
        "/new tab" => "Ctrl+T",
        "/new window" => "Ctrl+N",
        "/incognito" => "Ctrl+Shift+N",
        "/close" => "Ctrl+W",
        "/reopen" => "Ctrl+Shift+T",
        "/reload" => "Ctrl+R",
        "/find" => "Ctrl+F",
        "/location" => "Ctrl+L",
        "/bookmark" => "Ctrl+D",
        "/fill" => "Ctrl+\\",
        "/panel" => "Ctrl+Shift+E",
        "/notes panel" => "Ctrl+Shift+J",
        "/dictate" => "Ctrl+Shift+L",
        "/zoom in" => "Ctrl++",
        "/zoom out" => "Ctrl+-",
        "/zoom reset" => "Ctrl+0",
        _ => "",
    }
}

fn rank(entry: &Entry, needle: &str) -> Option<u8> {
    if needle.is_empty() || entry.aliases.contains(&needle) {
        return Some(0);
    }
    if entry.aliases.iter().any(|a| a.starts_with(needle)) || entry.lower_title.starts_with(needle) {
        return Some(1);
    }
    let text = &entry.search;
    let mut score = 2;
    for word in needle.split_whitespace() {
        if text
            .split(|c: char| !c.is_alphanumeric())
            .any(|part| part.starts_with(word))
        {
            continue;
        }
        if !text.contains(word) {
            return None;
        }
        score = 3;
    }
    Some(score)
}

fn favorites(store: &Store, platform: Platform) -> io::Result<Vec<String>> {
    let Some(bytes) = read_bytes(store, FAVORITES, 4096)? else {
        return Ok(vec![]);
    };
    let mut names: Vec<String> = serde_json::from_slice(&bytes)?;
    for name in &mut names {
        if name == "/dot" {
            *name = "/epoch".into();
        }
    }
    let mut seen = HashSet::new();
    if names.len() > MAX_PINS
        || names
            .iter()
            .any(|name| !seen.insert(name) || name.len() > 64 || !name.starts_with('/'))
    {
        return Err(io::Error::other("Couldn’t read favorite tools"));
    }
    // A pin from another build or platform must not grant a new command.
    Ok(names
        .into_iter()
        .filter(|n| commands().any(|(c, url, _)| c == n && platform.command_visible(url)))
        .collect())
}

fn invalid() -> io::Error {
    io::Error::other("This tool isn’t available here")
}

fn with_arguments(input: &str) -> Option<&'static str> {
    let text = input.trim();
    if super::question(text).is_some() {
        Some("/ask")
    } else if super::ghost_input(text).is_some() {
        Some("/ghosts")
    } else if super::dashboard_input(text).is_some() {
        Some("/dash")
    } else if super::visualizer_input(text).is_some() {
        Some("/visualizer")
    } else if super::lab_input(text).is_some() {
        Some("/lab")
    } else if super::profile_input(text).is_some() {
        Some("/profiles")
    } else if super::watch_input(text).is_some() {
        Some("/watch")
    } else if super::research_input(text).is_some() {
        Some("/do")
    } else if super::recall_input(text).is_some() {
        Some("/recall")
    } else if super::volume(text).is_some() {
        Some("/volume")
    } else {
        super::lookup::command(text)
    }
}

impl Tools {
    #[cfg(test)]
    pub(crate) fn answer(&mut self, store: &Store, chat: bool, action: &str, data: &str) -> Value {
        self.answer_for(Platform::current(), store, chat, action, data)
    }

    pub(crate) fn answer_for(
        &mut self,
        platform: Platform,
        store: &Store,
        chat: bool,
        action: &str,
        data: &str,
    ) -> Value {
        self.handle_for(platform, store, chat, action, data)
            .unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
    }

    fn handle_for(
        &mut self,
        platform: Platform,
        store: &Store,
        chat: bool,
        action: &str,
        data: &str,
    ) -> io::Result<Value> {
        if data.len() > 16384 {
            return Err(invalid());
        }
        let q: Request = serde_json::from_str(data).map_err(|_| invalid())?;
        if q.query.len() > MAX_INPUT || q.query.chars().any(char::is_control) {
            return Err(io::Error::other("Try a shorter search"));
        }
        let allowed = !q.private || super::lookup::allowed_in_private(&q.query);
        let visible = |url: &str| allowed && listed(platform, chat, q.private, url);
        let mut warning = "";
        if !q.private && self.favorites.is_none() {
            if let Ok(pins) = favorites(store, platform) {
                self.favorites = Some(pins);
            } else {
                warning = "Couldn’t open favorites. Tools are still available.";
            }
        }
        let pins = if q.private {
            &[][..]
        } else {
            self.favorites.as_deref().unwrap_or_default()
        };
        if action == "star" {
            if q.private
                || self.favorites.is_none()
                || !commands().any(|(name, url, _)| name == q.command && visible(url))
            {
                return Err(invalid());
            }
            let mut next = pins.to_owned();
            if let Some(i) = next.iter().position(|name| name == &q.command) {
                next.remove(i);
            } else if next.len() >= MAX_PINS {
                return Err(io::Error::other(
                    "Unstar a tool to make room. You can keep six favorites.",
                ));
            } else {
                next.push(q.command);
            }
            store
                .write_bytes_no_backup(FAVORITES, &serde_json::to_vec(&next)?)
                .map_err(|_| io::Error::other("Couldn’t save favorites"))?;
            self.favorites = Some(next);
            return Ok(json!({"ok":true}));
        }
        let draft = with_arguments(&q.query);
        if matches!(action, "run" | "slot") {
            let from_slot = action == "slot";
            let command = if from_slot {
                pins.get(q.slot.checked_sub(1).ok_or_else(invalid)?)
                    .ok_or_else(invalid)?
            } else {
                &q.command
            };
            let (name, _, _) = commands()
                .find(|&(name, url, _)| name == command && visible(url))
                .ok_or_else(invalid)?;
            if let Some(reason) = unavailable(&q, name) {
                return Err(io::Error::other(reason));
            }
            // Only a recognized leading slash may carry an argument, and only
            // to its matching command. Never append arbitrary search text.
            let input = if !from_slot && draft == Some(name) {
                q.query.trim()
            } else {
                name
            };
            return Ok(json!({"ok":true,"command":input}));
        }
        if action != "list" {
            return Err(invalid());
        }
        let needle = q.query.trim().trim_start_matches('/').trim().to_lowercase();
        let mut rows = vec![];
        let mut sections = vec![];
        for entry in INDEX.iter() {
            let (name, url, title) = entry.action;
            if !visible(url) {
                continue;
            }
            let (group, help) = description(name);
            if !sections.contains(&group) {
                sections.push(group);
            }
            if !q.section.is_empty() && q.section != group {
                continue;
            }
            let score = if let Some(action) = draft {
                if action != name {
                    continue;
                }
                0
            } else if let Some(score) = rank(entry, &needle) {
                score
            } else {
                continue;
            };
            let reason = unavailable(&q, name);
            let pin = pins.iter().position(|n| n == name).map(|p| p + 1);
            let label = match draft {
                Some("/volume") => super::volume(&q.query).map(|v| v.title),
                Some(_) => super::lookup::resolve(&q.query).map(|v| v.title),
                None => None,
            };
            let hint = match draft {
                Some("/tabs" | "/split") => "Match a title, site, group or tab number in this window",
                Some("/spaces" | "/history" | "/bookmarks") => "Use the local library in this profile",
                Some("/volume") | None => help,
                Some(_) => "Use the text you typed as a local draft",
            };
            let row = json!({"name":name,"title":label.as_deref().unwrap_or(title),
                "section":group,"hint":reason.unwrap_or(hint),"enabled":reason.is_none(),
                "slot":pin,"keys":shortcut(name)});
            let key = if needle.is_empty() {
                (0, pin.unwrap_or(usize::MAX), reason.is_some())
            } else {
                (score, usize::from(reason.is_some()), pin.is_none())
            };
            rows.push((key, row));
        }
        rows.sort_by_key(|row| row.0);
        let ordered = ["Tabs", "Read", "Create", "Media", "Chat", "Browser"]
            .into_iter()
            .filter(|v| sections.contains(v))
            .collect::<Vec<_>>();
        let rows = rows.into_iter().map(|(_, row)| row).collect::<Vec<_>>();
        Ok(
            json!({"ok":true, "sections":ordered, "items":rows, "canStar":!q.private && self.favorites.is_some(),"warning":warning}),
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use uuid::Uuid;
    struct Library(Store);
    impl Drop for Library {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.0.root());
        }
    }
    fn setup() -> (Library, Tools, Value) {
        (
            Library(Store::new(
                std::env::temp_dir().join(format!("epoch-tools-{}", Uuid::new_v4())),
            )),
            Tools::default(),
            json!({"page":true,"private":false,"muted":false,"pinned":false,"paired":false,"tabs":2}),
        )
    }

    #[test]
    fn settings_pin_survives_the_rename() {
        let (store, _, _) = setup();
        store.0.write_bytes_no_backup(FAVORITES, br#"["/dot"]"#).unwrap();
        assert_eq!(favorites(&store.0, Platform::current()).unwrap(), ["/epoch"]);
    }

    #[test]
    fn search_uses_the_bar_registry_filters_private_commands_and_preserves_no_query() {
        let (store, mut tools, mut q) = setup();
        let platform = Platform::current();
        let all = tools.answer(&store.0, true, "list", &q.to_string());
        assert_eq!(all["items"].as_array().unwrap().len(), commands().filter(|(_, url, _)| platform.command_visible(url)).count() - 1);
        for item in all["items"].as_array().unwrap() {
            assert_ne!(item["hint"], "", "{item}");
            let key = item["name"].as_str().unwrap();
            assert!(super::super::resolve(key, &[], true).is_some());
        }
        for (text, name) in [
            ("SCHEDULES", "/routines"),
            ("offline copy", "/reading save"),
            ("free memory", "/sleep"),
            ("viz", "/visualizer"),
            ("now playing", "/player"),
            ("/model", "/models"),
            ("zoom reset", "/zoom reset"),
            ("/new", "/new tab"),
        ] {
            q["query"] = json!(text);
            assert_eq!(
                tools.answer(&store.0, true, "list", &q.to_string())["items"][0]["name"],
                name,
                "{text}"
            );
        }
        for (text, name) in [
            ("/tabs secret garden", "/tabs"),
            ("/split secret garden", "/split"),
            ("/space secret garden", "/spaces"),
            ("/bookmarks secret garden", "/bookmarks"),
            ("/history secret garden", "/history"),
            ("/ghost https://garden.test/ secret garden", "/ghosts"),
            ("/do ghost secret garden", "/ghosts"),
        ] {
            q["query"] = json!(text);
            q["command"] = json!(name);
            let list = tools.answer(&store.0, true, "list", &q.to_string());
            assert_eq!(list["items"][0]["name"], name, "{text}");
            assert!(!list.to_string().contains("secret garden"));
            assert_eq!(tools.answer(&store.0, true, "run", &q.to_string())["command"], text);
            q["private"] = json!(true);
            let allowed = matches!(name, "/tabs" | "/split");
            let private = tools.answer(&store.0, true, "list", &q.to_string());
            assert_eq!(private["items"].as_array().unwrap().len(), usize::from(allowed));
            assert_eq!(tools.answer(&store.0, true, "run", &q.to_string())["ok"], allowed);
            q["private"] = json!(false);
        }
        q["query"] = json!("/ask secret garden?");
        assert!(
            tools.answer(&store.0, false, "list", &q.to_string())["items"]
                .as_array()
                .unwrap()
                .is_empty()
        );
        assert!(
            !tools
                .answer(&store.0, true, "list", &q.to_string())
                .to_string()
                .contains("secret garden")
        );
        q["command"] = json!("/ask");
        assert_eq!(
            tools.answer(&store.0, true, "run", &q.to_string())["command"],
            "/ask secret garden?"
        );
        q["private"] = json!(true);
        assert_eq!(tools.answer(&store.0, true, "run", &q.to_string())["ok"], false);
        q["query"] = json!("");
        let hidden = tools.answer(&store.0, true, "list", &q.to_string());
        for command in [
            "/ask", "/spaces", "/recall", "/do", "/compare", "/memory", "/groups", "/collect", "/import", "/reading",
            "/ghosts", "/take over", "/pause",
        ] {
            assert!(
                hidden["items"]
                    .as_array()
                    .unwrap()
                    .iter()
                    .all(|row| row["name"] != command)
            );
        }
        assert!(!store.0.root().join(FAVORITES).exists());
    }

    #[test]
    fn slots_validate_context_every_time_and_persist_only_the_command() {
        let (store, mut tools, mut q) = setup();
        q["query"] = json!("/do private question");
        for name in ["/do", "/ask", "/pin", "/outline", "/dash", "/sleep"] {
            q["command"] = json!(name);
            assert_eq!(tools.answer(&store.0, true, "star", &q.to_string())["ok"], true);
        }
        let file = std::fs::read_to_string(store.0.root().join(FAVORITES)).unwrap();
        assert_eq!(file, r#"["/do","/ask","/pin","/outline","/dash","/sleep"]"#);
        let mut tools = Tools::default();
        for bad in ["/anything", "/do private question", "/notes", "/tools"] {
            q["command"] = json!(bad);
            assert_eq!(tools.answer(&store.0, true, "star", &q.to_string())["ok"], false);
        }
        for (slot, command) in [
            (1, "/do"),
            (2, "/ask"),
            (3, "/pin"),
            (4, "/outline"),
            (5, "/dash"),
            (6, "/sleep"),
        ] {
            q["slot"] = json!(slot);
            assert_eq!(tools.answer(&store.0, true, "slot", &q.to_string())["command"], command);
        }
        q["slot"] = json!(2);
        assert_eq!(tools.answer(&store.0, false, "slot", &q.to_string())["ok"], false);
        q["slot"] = json!(4);
        q["page"] = json!(false);
        assert_eq!(tools.answer(&store.0, true, "slot", &q.to_string())["ok"], false);
        q["slot"] = json!(3);
        q["pinned"] = json!(true);
        assert_eq!(tools.answer(&store.0, true, "slot", &q.to_string())["ok"], false);
        q["slot"] = json!(5);
        q["private"] = json!(true);
        assert_eq!(tools.answer(&store.0, true, "slot", &q.to_string())["ok"], false);
        q["command"] = json!("/pin");
        assert_eq!(tools.answer(&store.0, true, "star", &q.to_string())["ok"], false);
        q["private"] = json!(false);
        assert_eq!(tools.answer(&store.0, true, "star", &q.to_string())["ok"], true);
        q["slot"] = json!(3);
        q["page"] = json!(true);
        assert_eq!(
            tools.answer(&store.0, true, "slot", &q.to_string())["command"],
            "/outline"
        );
    }
}
