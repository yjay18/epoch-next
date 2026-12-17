/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Address-bar resolver for Epoch Next: bangs, site keywords, and slash commands.
//!
//! Behaviour follows Epoch Browser (`app/site-keywords.js`, `app/bangs.json`, `app/command-list.js`).
//! Returning `None` means "not ours": Ladybird handles the text as before.

use std::collections::{HashMap, HashSet};
use std::sync::OnceLock;

use crate::platform::Platform;
use serde_json::Value;

pub(crate) mod lookup;
pub(crate) mod tools;

const MAX_INPUT_BYTES: usize = 2048;
const MAX_SITE_KEYWORDS: usize = 64;
const MAX_TEMPLATE_LEN: usize = 512;

const BANGS_JSON: &str = include_str!("../bangs.json");

pub const BUILTIN_SITE_KEYWORDS: &[(&str, &str, &str)] = &[
    (
        "yt",
        "YouTube",
        "https://www.youtube.com/results?search_query=%s",
    ),
    ("gh", "GitHub", "https://github.com/search?q=%s"),
    (
        "w",
        "Wikipedia",
        "https://en.wikipedia.org/w/index.php?search=%s",
    ),
    (
        "maps",
        "Google Maps",
        "https://www.google.com/maps/search/%s",
    ),
    ("amz", "Amazon", "https://www.amazon.com/s?k=%s"),
    ("r", "Reddit", "https://www.reddit.com/search/?q=%s"),
    ("npm", "npm", "https://www.npmjs.com/search?q=%s"),
    (
        "mdn",
        "MDN",
        "https://developer.mozilla.org/en-US/search?q=%s",
    ),
];

const SLASH_COMMANDS: &[(&str, &str, &str)] = &[
    ("/spaces", "about:spaces", "Spaces"),
    ("/compare", "about:compare", "Compare tabs"),
    ("/do", "about:research", "Research a question"),
    ("/ghosts", "about:epoch?action=ghosts", "Ghost tabs"),
    ("/ghost", "about:epoch?action=ghosts", "Ghost tabs"),
    ("/agents", "about:epoch?action=agents", "Connect an outside tool"),
    ("/mcp", "about:epoch?action=agents", "Connect an outside tool"),
    ("/pause", "about:epoch?action=pause-task", "Pause the Ghost task"),
    ("/take over", "about:epoch?action=take-task", "Take control of the Ghost tab"),
    ("/takeover", "about:epoch?action=take-task", "Take control of the Ghost tab"),
    ("/routines", "about:research?view=routines", "Research routines"),
    ("/schedules", "about:research?view=routines", "Research reminders"),
    ("/recall", "about:epoch?action=recall", "Recall · Search your library"),
    ("/rehearse", "about:research", "Review a research plan"),
    ("/visualizer", "about:visualizer", "Music visualizer"),
    ("/viz", "about:visualizer", "Music visualizer"),
    ("/visualize", "about:visualizer", "Music visualizer"),
    ("/pdf", "about:epoch?action=pdf", "Save as PDF"),
    ("/print", "about:epoch?action=print", "Print preview"),
    ("/pip", "about:epoch?action=pip", "Picture in Picture"),
    ("/fill", "about:epoch?action=fill", "Fill saved login"),
    ("/login", "about:epoch?action=fill", "Fill saved login"),
    ("/passwords", "about:passwords", "Saved passwords"),
    ("/electron", "about:epoch?action=electron", "Open in Epoch Browser"),
    ("/captions", "about:epoch?action=captions", "Live captions"),
    ("/subtitles", "about:epoch?action=captions", "Live captions"),
    ("/player", "about:epoch?action=player", "Media player"),
    ("/now playing", "about:epoch?action=player", "Media player"),
    ("/dash", "about:dashboard", "Dashboards"),
    ("/focus", "about:epoch?action=focus", "Focus timer and site pauses"),
    ("/watch", "about:epoch?action=watch", "Watch a page value"),
    ("/profiles", "about:epoch?action=profiles", "Switch or manage profiles"),
    ("/files", "about:files", "Browse and edit local files"),
    ("/lab", "about:epoch?action=lab", "Calculate and chart a table in Files"),
    ("/profile", "about:epoch?action=profiles", "Switch or manage profiles"),
    ("/capture", "about:epoch?action=capture", "Save page to inbox"),
    ("/inbox", "about:epoch?action=inbox", "Capture inbox"),
    ("/new doc", "about:epoch?action=new-note", "Create a note"),
    ("/work", "about:dashboard?id=work", "Work dashboard"),
    ("/personal", "about:dashboard?id=personal", "Personal dashboard"),
    ("/studio", "about:dashboard?id=studio", "Studio dashboard"),
    ("/tabs", "about:epoch?action=tabs", "Search open tabs"),
    ("/group", "about:epoch?action=group", "New tab group"),
    ("/ungroup", "about:epoch?action=ungroup", "Ungroup these tabs"),
    ("/organize", "about:epoch?action=sites", "Group tabs by site"),
    ("/expand groups", "about:epoch?action=expand", "Expand all groups"),
    ("/sleep", "about:epoch?action=sleep", "Sleep background tabs"),
    ("/snooze", "about:epoch?action=snooze", "Snooze this tab until later"),
    ("/snoozed", "about:epoch?action=snoozed", "Manage snoozed tabs"),
    ("/duplicates", "about:epoch?action=duplicates", "Sleep duplicate tabs"),
    ("/split", "about:epoch?action=split", "Split with another tab"),
    ("/swap", "about:epoch?action=swap", "Swap split sides"),
    ("/other", "about:epoch?action=other", "Focus the other side"),
    ("/unsplit", "about:epoch?action=unsplit", "Leave split view"),
    ("/notes", "about:notes", "Notes"),
    ("/notes panel", "about:notes?action=panel", "Toggle notes panel"),
    ("/draw", "about:draw", "Canvas"),
    ("/dictate", "about:epoch?action=dictate", "Dictate"),
    ("/reader", "about:reading-list?action=reader", "Reader mode"),
    ("/read aloud", "about:reading-list?action=speak", "Read aloud"),
    ("/listen", "about:reading-list?action=listen", "Listen to unread articles"),
    ("/reading", "about:reading-list", "Reading list"),
    ("/collect", "about:epoch?action=collect", "Collect tab links into a note"),
    ("/reading list", "about:reading-list", "Reading list"),
    ("/highlights", "about:reading-list?filter=highlights", "Highlights"),
    (
        "/reading save",
        "about:reading-list?action=save",
        "Save to reading list",
    ),
    ("/chat", "about:chat", "Chat"),
    ("/panel", "about:chat?action=panel", "Toggle chat panel"),
    ("/ask", "about:chat?action=ask", "Ask about this page"),
    ("/tldr", "about:chat?action=tldr", "Summarize this page"),
    ("/usage", "about:chat?view=usage", "Chat usage"),
    ("/models", "about:chat?view=models", "Chat models"),
    ("/memory", "about:chat?view=memory", "Chat memories"),
    ("/epoch", "about:epoch-settings", "Epoch Next settings"),
    ("/looks", "about:looks", "Looks"),
    ("/look", "about:looks", "Appearance and colors"),
    ("/settings", "about:settings", "Settings"),
    ("/start", "about:epoch-settings#home", "Start page settings"),
    ("/history", "about:history", "History"),
    ("/bookmarks", "about:bookmarks", "Bookmarks"),
    ("/downloads", "about:downloads", "Downloads"),
    ("/home", "about:newtab", "Home"),
    ("/pin", "about:epoch?action=pin", "Pin this tab"),
    ("/unpin", "about:epoch?action=unpin", "Unpin this tab"),
    ("/mute", "about:epoch?action=mute", "Mute this tab"),
    ("/unmute", "about:epoch?action=unmute", "Unmute this tab"),
    ("/trail", "about:epoch?action=trail", "Show this tab’s path and branches"),
    ("/outline", "about:epoch?action=outline", "Jump to a heading on this page"),
    ("/volume", "about:epoch?action=volume", "Tab volume · 0 to 100%"),
    ("/duplicate", "about:epoch?action=duplicate", "Duplicate this tab"),
    ("/reopen", "about:epoch?action=reopen", "Reopen a closed tab"),
    ("/next tab", "about:epoch?action=next", "Next tab"),
    ("/previous tab", "about:epoch?action=previous", "Previous tab"),
    ("/sidebar", "about:epoch?action=sidebar", "Toggle sidebar"),
    ("/new tab", "about:epoch?action=new", "Open a new tab"),
    ("/bookmark", "about:epoch?action=bookmark", "Toggle bookmark"),
    ("/tools", "about:epoch?action=tools", "All Epoch Next tools"),
    ("/shortcuts", "about:epoch?action=tools", "Keyboard shortcuts"),
    ("/new", "about:epoch?action=new", "Open a new tab"),
    ("/new window", "about:epoch?action=window", "New window"),
    ("/incognito", "about:epoch?action=private", "New private window"),
    ("/reload", "about:epoch?action=reload", "Reload this page"),
    ("/tasks", "about:epoch?action=tasks", "Task manager"),
    ("/performance", "about:epoch?action=performance", "Performance"),
    ("/limiter", "about:epoch?action=performance", "Performance"),
    ("/close", "about:epoch?action=close", "Close this tab"),
    ("/close others", "about:epoch?action=close-others", "Close other tabs"),
    ("/close right", "about:epoch?action=close-right", "Close tabs to the right"),
    ("/move window", "about:epoch?action=move-window", "Move to a new window"),
    ("/temporary", "about:epoch?action=temporary", "New temporary window"),
    ("/open file", "about:epoch?action=open-file", "Open a file"),
    ("/fullscreen", "about:epoch?action=fullscreen", "Toggle full screen"),
    ("/present", "about:epoch?action=present", "Presentation mode"),
    ("/devtools", "about:epoch?action=devtools", "Developer tools menu"),
    ("/translate", "about:epoch?action=translate", "Translate this page"),
    ("/site", "about:epoch?action=site", "Site settings"),
    ("/block", "about:epoch?action=block", "Toggle blocking on this site"),
    ("/find", "about:epoch?action=find", "Find in page"),
    ("/eyedropper", "about:epoch?action=eyedropper", "Pick a page color"),
    ("/ruler", "about:epoch?action=ruler", "Measure part of this page"),
    ("/ocr", "about:epoch?action=ocr", "Read text in a selected area"),
    ("/text lens", "about:epoch?action=ocr", "Read text in a selected area"),
    ("/tile", "about:epoch?action=tile", "Pin a live region of this page"),
    ("/screenshot", "about:epoch?action=screenshot", "Take a screenshot"),
    ("/screenshot page", "about:epoch?action=screenshot-page", "Screenshot the whole page"),
    ("/copy link", "about:epoch?action=copy", "Copy page link"),
    ("/location", "about:epoch?action=location", "Open location"),
    ("/zoom in", "about:epoch?action=zoom-in", "Zoom in"),
    ("/zoom out", "about:epoch?action=zoom-out", "Zoom out"),
    ("/zoom reset", "about:epoch?action=zoom-reset", "Actual size"),
    ("/space", "about:spaces", "Spaces"),
    ("/model", "about:chat?view=models", "Chat models"),
    ("/import", "about:epoch-settings#electron-import-heading", "Import from Epoch Browser"),
    ("/tour", "about:tour", "Take the Epoch Next tour"),
    ("/guide", "about:epoch", "Epoch Next field guide"),
    ("/help", "about:epoch", "Epoch Next field guide"),
];

/// Keep question text in the editing session, never in the destination URL.
/// Reserve this prefix even on oversized input so an invalid draft cannot become a search.
pub(crate) fn question(input: &str) -> Option<&str> {
    let (head, rest) = input.trim().split_once(char::is_whitespace)?;
    head.eq_ignore_ascii_case("/ask").then(|| rest.trim())
}

fn regular_window_only(url: &str) -> bool {
    const SCOPED_PAGES: &[&str] = &[
        "about:chat", "about:notes", "about:draw", "about:reading-list", "about:looks", "about:files",
        "about:spaces", "about:dashboard", "about:compare", "about:visualizer", "about:research", "about:passwords", "about:epoch-settings#electron-import-heading",
    ];
    SCOPED_PAGES.iter().any(|page| url.starts_with(page))
        || matches!(
            url.strip_prefix("about:epoch?action="),
            Some("profiles" | "performance" | "lab" | "focus" | "agents" | "ghosts" | "pause-task" | "take-task" |
                "group" | "sites" | "expand" | "sleep" | "snooze" | "snoozed" | "duplicates" | "collect" | "trail" | "outline" | "recall" | "player" |
                "capture" | "inbox" | "watch" | "new-note" | "ungroup" | "block" | "move-window" | "temporary" | "tile" | "ocr" | "present" | "pip" | "fill" | "electron" | "captions" | "print" | "pdf" | "dictate")
        )
}

fn requires_chat(url: &str) -> bool {
    url.starts_with("about:chat") || url == "about:epoch?action=agents"
}

pub(crate) fn recall_input(input: &str) -> Option<&str> {
    let (head, rest) = input.trim().split_once(char::is_whitespace)?;
    head.eq_ignore_ascii_case("/recall").then(|| rest.trim())
}

pub(crate) fn watch_input(input: &str) -> Option<&str> {
    let text=input.trim();
    let (head,rest)=text.split_once(char::is_whitespace).unwrap_or((text,""));
    head.eq_ignore_ascii_case("/watch").then(||rest.trim())
}

pub(crate) fn visualizer_input(input: &str) -> Option<&str> {
    let text = input.trim();
    let (head, rest) = text.split_once(char::is_whitespace).unwrap_or((text, ""));
    ["/viz", "/visualizer", "/visualize"].iter()
        .any(|alias| head.eq_ignore_ascii_case(alias)).then(|| rest.trim())
}

pub(crate) fn lab_input(input: &str) -> Option<&str> {
    let text = input.trim();
    let (head, rest) = text.split_once(char::is_whitespace).unwrap_or((text, ""));
    head.eq_ignore_ascii_case("/lab").then(|| rest.trim())
}

pub(crate) fn profile_input(input: &str) -> Option<&str> {
    let text = input.trim();
    let (head, rest) = text.split_once(char::is_whitespace).unwrap_or((text, ""));
    (head.eq_ignore_ascii_case("/profile") || head.eq_ignore_ascii_case("/profiles")).then(|| rest.trim())
}

pub(crate) fn reserved_command(input: &str) -> bool {
    SLASH_COMMANDS.iter().any(|(command, _, _)| input.eq_ignore_ascii_case(command))
}

pub(crate) fn dashboard_input(input: &str) -> Option<(bool, &str)> {
    let (head, rest) = input.trim().split_once(char::is_whitespace)?;
    if !head.eq_ignore_ascii_case("/dash") {
        return None;
    }
    let rest = rest.trim();
    let (verb, name) = rest.split_once(char::is_whitespace).unwrap_or((rest, ""));
    if verb.eq_ignore_ascii_case("new") {
        Some((true, name.trim()))
    } else {
        Some((false, rest))
    }
}

/// Reserve the full draft before general /do handling, even for invalid or oversized input.
pub(crate) fn ghost_input(input: &str) -> Option<&str> {
    let (head, rest) = input.trim().split_once(char::is_whitespace)?;
    let rest = rest.trim();
    if head.eq_ignore_ascii_case("/ghosts") || head.eq_ignore_ascii_case("/ghost") {
        return Some(rest);
    }
    let (mode, draft) = rest.split_once(char::is_whitespace).unwrap_or((rest, ""));
    (head.eq_ignore_ascii_case("/do") && mode.eq_ignore_ascii_case("ghost")).then(|| draft.trim())
}

pub(crate) fn research_input(input: &str) -> Option<(&'static str, &str)> {
    let (head, rest) = input.trim().split_once(char::is_whitespace)?;
    ["/do", "/rehearse"].into_iter().find(|cmd|head.eq_ignore_ascii_case(cmd))
        .map(|cmd|(cmd,rest.trim()))
}

/// Consume the whole command even on invalid input. Keep only a normalized
/// percentage in its destination, never the text the user typed.
fn volume(input: &str) -> Option<BarResolution> {
    let (command, value) = input.trim().split_once(char::is_whitespace)?;
    if !command.eq_ignore_ascii_case("/volume") {
        return None;
    }
    let value = value.trim();
    let digits = value.strip_suffix('%').unwrap_or(value);
    let level = (digits.len() <= 3 && digits.bytes().all(|b| b.is_ascii_digit()))
        .then(|| digits.parse::<u8>().ok())
        .flatten()
        .filter(|&n| n <= 100);
    Some(match level {
        Some(percent) => BarResolution {
            url: format!("about:epoch?action=volume.{percent}"),
            title: format!("Set tab volume to {percent}%"),
        },
        None => BarResolution {
            url: "about:epoch?action=volume".into(),
            title: "Choose a volume from 0 to 100%".into(),
        },
    })
}

/// None hands a path or an unknown command back to Ladybird. An empty set consumes
/// a recognized command whose rows must stay hidden in this window.
pub(crate) fn suggestions(input: &str, private: bool, chat: bool, count: usize) -> Option<Value> {
    suggestions_for(Platform::current(), input, private, chat, count)
}

pub(crate) fn suggestions_for(
    platform: Platform,
    input: &str,
    private: bool,
    chat: bool,
    count: usize,
) -> Option<Value> {
    let text = input.trim();
    let prefix = text.strip_prefix('/')?;
    if let Some(rows) = lookup::suggestions(text, private, count) {
        return Some(rows);
    }
    if let Some((create, _)) = dashboard_input(text) {
        if private || count == 0 || text.len() > MAX_INPUT_BYTES {
            return Some(Value::Array(Vec::new()));
        }
        let title = if create { "New dashboard" } else { "Open dashboard" };
        return Some(serde_json::json!([{
            "command":"/dash","title":title,"url":"about:epoch?action=dashboard","exact":true,"draft":true
        }]));
    }
    if let Some(level) = volume(text) {
        if count == 0 || text.len() > MAX_INPUT_BYTES {
            return Some(Value::Array(Vec::new()));
        }
        return Some(serde_json::json!([{
            "command":"/volume","title":level.title,"url":level.url,"exact":true,"draft":false
        }]));
    }
    let research = research_input(text);
    let recall = recall_input(text).is_some();
    let ghost = ghost_input(text).is_some();
    let watch = watch_input(text).is_some_and(|label| !label.is_empty());
    let profile = profile_input(text).is_some_and(|name| !name.is_empty());
    let lab = lab_input(text).is_some_and(|task| !task.is_empty());
    let visualizer = visualizer_input(text).is_some_and(|args| !args.is_empty());
    let draft = ghost || recall || watch || profile || lab || visualizer || question(text).is_some() || research.is_some();
    if draft && text.len() > MAX_INPUT_BYTES {
        return Some(Value::Array(vec![]));
    }
    if !draft && (prefix.len() > 80 || prefix.contains(['/', '\\', '.', ':'])) {
        return None;
    }
    let needle = if visualizer {
        "visualizer".to_owned()
    } else if lab {
        "lab".to_owned()
    } else if profile {
        "profiles".to_owned()
    } else if watch {
        "watch".to_owned()
    } else if ghost {
        "ghosts".to_owned()
    } else if recall {
        "recall".to_owned()
    } else if draft {
        research.map(|(cmd,_)| &cmd[1..]).unwrap_or("ask").to_string()
    } else {
        prefix.to_ascii_lowercase()
    };
    let mut matched = false;
    let mut rows = vec![];
    for &(command, url, title) in SLASH_COMMANDS {
        if !platform.command_visible(url) {
            continue;
        }
        let name = &command[1..];
        let rank = if name == needle {
            0
        } else if draft {
            continue;
        } else if name.starts_with(&needle) {
            1
        } else if title
            .split_whitespace()
            .any(|word| word.to_ascii_lowercase().starts_with(&needle))
        {
            2
        } else {
            continue;
        };
        matched = true;
        if (requires_chat(url) && !chat) || (private && regular_window_only(url)) {
            continue;
        }
        rows.push((rank, command, url, title));
    }
    if !matched {
        return None;
    }
    rows.sort_by_key(|r| r.0);
    let mut shown = HashSet::new();
    let items = rows
        .into_iter()
        .filter(|&(_, _, url, _)| shown.insert(url))
        .take(count)
        .map(|(rank, command, url, title)| {
            serde_json::json!({
                "command": command, "title": title, "url": url, "exact": rank == 0, "draft": draft,
            })
        })
        .collect();
    Some(Value::Array(items))
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SiteKeyword {
    pub keyword: String,
    pub template: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct BarResolution {
    pub url: String,
    pub title: String,
}

struct BangEntry {
    name: String,
    template: String,
    domain: String,
    plus: bool,
}

pub struct BangIndex {
    entries: Vec<BangEntry>,
    by_trigger: HashMap<String, usize>,
}

static BANGS: OnceLock<BangIndex> = OnceLock::new();

pub fn default_site_keywords() -> Vec<SiteKeyword> {
    BUILTIN_SITE_KEYWORDS
        .iter()
        .map(|&(keyword, _, template)| SiteKeyword {
            keyword: keyword.to_string(),
            template: template.to_string(),
        })
        .collect()
}

pub fn parse_bangs_index() -> BangIndex {
    parse_bangs_json(BANGS_JSON)
}

fn bangs() -> &'static BangIndex {
    BANGS.get_or_init(parse_bangs_index)
}

fn parse_bangs_json(raw: &str) -> BangIndex {
    let Ok(Value::Object(mut root)) = serde_json::from_str::<Value>(raw) else {
        return BangIndex {
            entries: Vec::new(),
            by_trigger: HashMap::new(),
        };
    };
    let Some(Value::Array(raw_entries)) = root.remove("entries") else {
        return BangIndex {
            entries: Vec::new(),
            by_trigger: HashMap::new(),
        };
    };

    let mut entries = Vec::with_capacity(raw_entries.len());
    let mut by_trigger = HashMap::with_capacity(raw_entries.len() + raw_entries.len() / 3);

    for item in raw_entries {
        let Value::Array(mut fields) = item else {
            continue;
        };
        if fields.len() < 4 {
            continue;
        }
        let plus = fields.get(4).and_then(Value::as_i64).is_some_and(|v| v != 0);
        let mut iter = fields.drain(..4);
        let (
            Some(Value::Array(triggers)),
            Some(Value::String(name)),
            Some(Value::String(template)),
            Some(Value::String(domain)),
        ) = (iter.next(), iter.next(), iter.next(), iter.next())
        else {
            continue;
        };

        let index = entries.len();
        entries.push(BangEntry {
            name,
            template,
            domain,
            plus,
        });
        for trigger in triggers {
            if let Value::String(t) = trigger {
                by_trigger.entry(t).or_insert(index);
            }
        }
    }

    BangIndex {
        entries,
        by_trigger,
    }
}

pub fn validate_site_keywords(rows: &[SiteKeyword]) -> Result<Vec<SiteKeyword>, &'static str> {
    if rows.len() > MAX_SITE_KEYWORDS {
        return Err("Use up to 64 site keywords");
    }
    let mut used = HashSet::with_capacity(rows.len());
    let mut validated = Vec::with_capacity(rows.len());
    for row in rows {
        let keyword = row.keyword.trim().to_ascii_lowercase();
        let template = row.template.trim();
        if !is_valid_keyword(&keyword) || !used.insert(keyword.clone()) {
            return Err("Use a unique keyword");
        }
        validate_template(template)?;
        validated.push(SiteKeyword {
            keyword,
            template: template.to_string(),
        });
    }
    Ok(validated)
}

fn is_valid_keyword(keyword: &str) -> bool {
    let bytes = keyword.as_bytes();
    if bytes.is_empty() || bytes.len() > 24 {
        return false;
    }
    bytes[0].is_ascii_lowercase()
        && bytes[1..]
            .iter()
            .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit() || *b == b'-')
}

fn is_bang_keyword_token(word: &str) -> bool {
    let Some(rest) = word.strip_prefix('!') else {
        return false;
    };
    let bytes = rest.as_bytes();
    !bytes.is_empty()
        && bytes[0].is_ascii_alphabetic()
        && bytes[1..]
            .iter()
            .all(|b| b.is_ascii_alphanumeric() || *b == b'-')
}

pub fn validate_template(template: &str) -> Result<(), &'static str> {
    if template.len() > MAX_TEMPLATE_LEN
        || template.matches("%s").count() != 1
        || template.bytes().any(|b| b <= 0x20 || b == 0x7f)
    {
        return Err("Use an HTTPS URL with one %s");
    }

    let Some(prefix) = template.get(..8) else {
        return Err("Use an HTTPS URL with %s in its path or query");
    };
    if !prefix.eq_ignore_ascii_case("https://") {
        return Err("Use an HTTPS URL with %s in its path or query");
    }

    let after_scheme = &template[8..];
    let authority_end = after_scheme
        .find(['/', '?', '#', '\\'])
        .unwrap_or(after_scheme.len());
    let authority = &after_scheme[..authority_end];

    if authority.is_empty() || authority.contains('@') || authority.contains("%s") {
        return Err("Use an HTTPS URL with %s in its path or query");
    }

    if !is_valid_authority(authority) {
        return Err("Use an HTTPS URL with %s in its path or query");
    }

    Ok(())
}

fn is_valid_authority(authority: &str) -> bool {
    if let Some(rest) = authority.strip_prefix('[') {
        let Some(close) = rest.find(']') else {
            return false;
        };
        let host = &rest[..close];
        if host.is_empty()
            || !host
                .bytes()
                .all(|b| b.is_ascii_hexdigit() || b == b':' || b == b'.')
        {
            return false;
        }
        let trailing = &rest[close + 1..];
        if trailing.is_empty() {
            return true;
        }
        let Some(port) = trailing.strip_prefix(':') else {
            return false;
        };
        return port.is_empty() || port.parse::<u16>().is_ok();
    }

    let (host, port) = match authority.split_once(':') {
        Some((h, p)) => (h, Some(p)),
        None => (authority, None),
    };
    if host.is_empty()
        || host.bytes().any(|b| {
            matches!(
                b,
                b'<' | b'>' | b'[' | b']' | b'^' | b'|' | b':' | b'@' | b'%' | b'\\' | b'/' | b'?' | b'#'
            )
        })
    {
        return false;
    }
    if let Some(port) = port
        && !port.is_empty()
        && (!port.bytes().all(|b| b.is_ascii_digit()) || port.parse::<u16>().is_err())
    {
        return false;
    }
    true
}

fn has_scheme_prefix(s: &str) -> bool {
    let bytes = s.as_bytes();
    if bytes.is_empty() || !bytes[0].is_ascii_alphabetic() {
        return false;
    }
    for &b in &bytes[1..] {
        if b == b':' {
            return true;
        }
        if !(b.is_ascii_alphanumeric() || b == b'+' || b == b'.' || b == b'-') {
            return false;
        }
    }
    false
}

/// Matches Epoch Browser's `/^\S+\.[a-z]{2,}[/?:#]/i`.
fn looks_like_host_with_suffix(s: &str) -> bool {
    let Some(first) = s.split_whitespace().next() else {
        return false;
    };
    let bytes = first.as_bytes();
    for i in 1..bytes.len() {
        if bytes[i] != b'.' {
            continue;
        }
        let mut j = i + 1;
        while j < bytes.len() && bytes[j].is_ascii_alphabetic() {
            j += 1;
        }
        if j - (i + 1) >= 2 && j < bytes.len() && matches!(bytes[j], b'/' | b'?' | b':' | b'#') {
            return true;
        }
    }
    false
}

fn encode_uri_component(text: &str, space_as_plus: bool) -> String {
    const HEX: &[u8; 16] = b"0123456789ABCDEF";
    let mut out = String::with_capacity(text.len());
    for byte in text.bytes() {
        if byte.is_ascii_alphanumeric()
            || matches!(
                byte,
                b'-' | b'_' | b'.' | b'!' | b'~' | b'*' | b'\'' | b'(' | b')'
            )
        {
            out.push(byte as char);
        } else if byte == b' ' && space_as_plus {
            out.push('+');
        } else {
            out.push('%');
            out.push(HEX[(byte >> 4) as usize] as char);
            out.push(HEX[(byte & 0x0f) as usize] as char);
        }
    }
    out
}

fn site_keyword_display_name(row: &SiteKeyword) -> String {
    if let Some(&(_, name, _)) = BUILTIN_SITE_KEYWORDS
        .iter()
        .find(|&&(k, _, t)| k == row.keyword && t == row.template)
    {
        return name.to_string();
    }
    let after_scheme = row.template.get(8..).unwrap_or("");
    let host_end = after_scheme
        .find([':', '/', '?', '#', '\\'])
        .unwrap_or(after_scheme.len());
    let host = after_scheme[..host_end].to_ascii_lowercase();
    host.strip_prefix("www.").unwrap_or(&host).to_string()
}

/// Resolves address-bar `input` against slash commands, owner `site_keywords`, and (when
/// `bangs_enabled` is true) bundled bangs. Returns `None` when Ladybird should handle `input`.
pub fn resolve(
    input: &str,
    site_keywords: &[SiteKeyword],
    bangs_enabled: bool,
) -> Option<BarResolution> {
    resolve_for(Platform::current(), input, site_keywords, bangs_enabled)
}

pub fn resolve_for(
    platform: Platform,
    input: &str,
    site_keywords: &[SiteKeyword],
    bangs_enabled: bool,
) -> Option<BarResolution> {
    if let Some(result) = lookup::resolve(input) {
        return Some(result);
    }
    if let Some(level) = volume(input) {
        return Some(level);
    }
    if question(input).is_some() {
        return resolve_for(platform, "/ask", site_keywords, bangs_enabled);
    }
    if visualizer_input(input).is_some_and(|args| !args.is_empty()) {
        return resolve_for(platform, "/visualizer", site_keywords, bangs_enabled);
    }
    if lab_input(input).is_some_and(|task| !task.is_empty()) {
        return resolve_for(platform, "/lab", site_keywords, bangs_enabled);
    }
    if profile_input(input).is_some_and(|name| !name.is_empty()) {
        return resolve_for(platform, "/profiles", site_keywords, bangs_enabled);
    }
    if recall_input(input).is_some() {
        return resolve_for(platform, "/recall", site_keywords, bangs_enabled);
    }
    if ghost_input(input).is_some() {
        return resolve_for(platform, "/ghosts", site_keywords, bangs_enabled);
    }
    if watch_input(input).is_some_and(|label|!label.is_empty()) {
        return resolve_for(platform, "/watch", site_keywords, bangs_enabled);
    }
    if let Some((create, _)) = dashboard_input(input) {
        return Some(BarResolution {
            url: "about:epoch?action=dashboard".into(),
            title: if create { "New dashboard" } else { "Open dashboard" }.into(),
        });
    }
    if let Some((command,_)) = research_input(input) {
        return resolve_for(platform, command, site_keywords, bangs_enabled);
    }
    if input.len() > MAX_INPUT_BYTES {
        return None;
    }
    let trimmed = input.trim();
    if trimmed.is_empty() {
        return None;
    }

    if trimmed.starts_with('/') {
        for &(command, url, title) in SLASH_COMMANDS {
            if trimmed.eq_ignore_ascii_case(command) && platform.command_visible(url) {
                return Some(BarResolution {
                    url: url.to_string(),
                    title: title.to_string(),
                });
            }
        }
        return None;
    }

    if has_scheme_prefix(trimmed) || looks_like_host_with_suffix(trimmed) {
        return None;
    }

    let mut words: Vec<&str> = trimmed.split_whitespace().collect();

    let mut matched_row: Option<&SiteKeyword> = None;
    if bangs_enabled
        && let Some(at) = words.iter().position(|w| {
            is_bang_keyword_token(w)
                && site_keywords
                    .iter()
                    .any(|row| row.keyword.eq_ignore_ascii_case(&w[1..]))
        })
    {
        let token = words.remove(at);
        matched_row = site_keywords
            .iter()
            .find(|row| row.keyword.eq_ignore_ascii_case(&token[1..]));
    } else if words.len() > 1
        && let Some(row) = site_keywords
            .iter()
            .find(|row| row.keyword.eq_ignore_ascii_case(words[0]))
    {
        words.remove(0);
        matched_row = Some(row);
    }

    if let Some(row) = matched_row {
        let query = words.join(" ");
        if query.is_empty() {
            return None;
        }
        let encoded = encode_uri_component(&query, false);
        let url = row.template.replacen("%s", &encoded, 1);
        let name = site_keyword_display_name(row);
        return Some(BarResolution {
            url,
            title: format!("Search {name} for {query}"),
        });
    }

    if bangs_enabled && words.iter().any(|w| w.starts_with('!')) {
        let index = bangs();
        if let Some(at) = words.iter().position(|w| {
            w.strip_prefix('!')
                .is_some_and(|t| index.by_trigger.contains_key(&t.to_lowercase()))
        }) {
            let token = words.remove(at);
            let trigger = token[1..].to_lowercase();
            let bang = &index.entries[index.by_trigger[&trigger]];
            let query = words.join(" ");
            if query.is_empty() || !bang.template.contains("%s") {
                return Some(BarResolution {
                    url: format!("https://{}", bang.domain),
                    title: format!("Open {}", bang.name),
                });
            }
            let encoded = encode_uri_component(&query, bang.plus);
            return Some(BarResolution {
                url: bang.template.replacen("%s", &encoded, 1),
                title: format!("Search {} for {query}", bang.name),
            });
        }
    }

    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tab_volume_never_becomes_a_search_and_suggestions_keep_the_amount() {
        for (text, amount) in [("/volume 0", "0"), (" /VOLUME 030% ", "30"), ("/volume 100", "100")] {
            let target = format!("about:epoch?action=volume.{amount}");
            assert_eq!(resolve(text, &[], true).unwrap().url, target);
            assert_eq!(suggestions(text, true, false, 8).unwrap()[0]["url"], target);
        }
        for text in ["/volume", "/volume -1", "/volume 101", "/volume 3.5", "/volume XXX?secret"] {
            assert_eq!(resolve(text, &[], false).unwrap().url, "about:epoch?action=volume");
        }
        assert!(resolve("/volume/Downloads", &[], false).is_none());
    }

    #[test]
    fn picker_is_local_ranked_private_and_path_safe() {
        assert!(suggestions("/tmp/x", false, true, 6).is_none());
        assert!(suggestions("//example.com", false, true, 6).is_none());
        assert!(suggestions("cat", false, true, 6).is_none());
        let rows = suggestions("/reading", false, true, 6).unwrap();
        assert_eq!(rows[0]["command"], "/reading");
        assert_eq!(rows[1]["command"], "/reading save");
        assert_eq!(rows.as_array().unwrap().len(), 2);
        assert_eq!(suggestions("/CAN", false, false, 1).unwrap()[0]["command"], "/draw");
        assert_eq!(suggestions("/tile", true, true, 6).unwrap(), serde_json::json!([]));
        assert_eq!(suggestions("/ocr", true, true, 6).unwrap(), serde_json::json!([]));
        assert_eq!(suggestions("/text lens", true, true, 6).unwrap(), serde_json::json!([]));
        assert_eq!(suggestions("/snooze", true, true, 6).unwrap(), serde_json::json!([]));
        assert_eq!(suggestions("/snooze", false, false, 6).unwrap()[0]["command"], "/snooze");
        assert_eq!(suggestions("/tile", false, false, 6).unwrap()[0]["command"], "/tile");
        assert_eq!(suggestions("/fill", true, true, 6).unwrap(), serde_json::json!([]));
        assert_eq!(suggestions("/login", false, false, 6).unwrap()[0]["url"], "about:epoch?action=fill");
        assert_eq!(resolve("/login", &[], true).unwrap().url, "about:epoch?action=fill");
        #[cfg(target_os = "macos")]
        {
            assert_eq!(suggestions("/electron", true, true, 6).unwrap(), serde_json::json!([]));
            assert_eq!(resolve("/electron", &[], false).unwrap().url, "about:epoch?action=electron");
        }
        let private = suggestions("/", true, true, 64).unwrap().to_string();
        assert!(private.contains("about:history"));
        for forbidden in [
            "about:chat", "about:notes", "about:reading-list", "about:draw", "about:spaces",
            "about:dashboard", "about:compare", "about:visualizer", "about:research", "about:epoch?action=group",
            "about:epoch?action=sites", "about:epoch?action=expand", "about:epoch?action=sleep",
            "about:epoch?action=duplicates", "about:epoch?action=collect", "about:epoch?action=player",
            "about:epoch?action=capture", "about:epoch?action=inbox", "about:epoch?action=new-note",
        ] {
            assert!(!private.contains(forbidden));
        }
        assert_eq!(
            suggestions("/ask explain", false, false, 8).unwrap(),
            serde_json::json!([])
        );
        assert_eq!(
            suggestions("/ask explain", true, true, 8).unwrap(),
            serde_json::json!([])
        );
        assert_eq!(suggestions("/", false, true, 3).unwrap().as_array().unwrap().len(), 3);
    }

    #[test]
    fn ghost_goals_and_sites_never_travel_in_the_destination() {
        #[cfg(any(target_os = "macos", target_os = "linux"))]
        for cmd in ["/agents", "/mcp"] {
            assert_eq!(suggestions(cmd, false, false, 8).unwrap(), serde_json::json!([]));
            assert_eq!(suggestions(cmd, true, true, 8).unwrap(), serde_json::json!([]));
            assert_eq!(suggestions(cmd, false, true, 8).unwrap()[0]["url"], "about:epoch?action=agents");
        }
        for input in ["/ghost secret", "/ghosts https://secret.example.org/path", "/Do  GHost",
            "/do ghost secret", &format!("/ghost secret{}", "x".repeat(9000))] {
            assert_eq!(resolve(input, &[], true).unwrap().url, "about:epoch?action=ghosts");
            let rows = suggestions(input, false, false, 8).unwrap();
            assert!(!rows.to_string().contains("secret"));
            assert_eq!(suggestions(input, true, true, 8).unwrap(), serde_json::json!([]));
        }
        assert_eq!(resolve("/do ghost stories", &[], true).unwrap().url, "about:epoch?action=ghosts");
        assert_eq!(resolve("/do ghostwriting", &[], true).unwrap().url, "about:research");
        assert!(ghost_input("/ghost/site").is_none());
    }

    #[test]
    fn research_drafts_stay_local_without_chat_or_a_valid_length() {
        for input in [
            "/do secret/key?q=what?",
            "  /REHEARSE\tsecret topic",
            &format!("/do secret{}", "z".repeat(9000)),
        ] {
            assert_eq!(resolve(input, &[], true).unwrap().url, "about:research");
            let rows = suggestions(input, false, false, 8).unwrap();
            assert!(!rows.to_string().contains("secret"));
            assert_eq!(suggestions(input, true, true, 8).unwrap(), serde_json::json!([]));
            assert!(research_input(input).unwrap().1.starts_with("secret"));
        }
        assert!(research_input("/docs/work").is_none());
        assert_eq!(suggestions("/do task", false, false, 8).unwrap()[0]["draft"], true);
    }

    #[test]
    fn recall_terms_stay_out_of_urls_history_and_private_suggestions() {
        for input in [
            " /Recall   secret/key?q=what? ",
            "/recall\tsecret",
            &format!("/recall secret{}", "x".repeat(9000)),
        ] {
            assert_eq!(resolve(input, &[], true).unwrap().url, "about:epoch?action=recall");
            let rows = suggestions(input, false, false, 8).unwrap();
            assert!(!rows.to_string().contains("secret"));
            assert_eq!(suggestions(input, true, true, 8).unwrap(), serde_json::json!([]));
            assert!(recall_input(input).unwrap().starts_with("secret"));
        }
        assert!(recall_input("/recall/work").is_none());
    }

    #[test]
    fn question_text_never_enters_a_url_or_row_label() {
        for input in [
            " /ASK   secret/key?q=what? ",
            "/ask\tsecret",
            &format!("/ask secret{}", "x".repeat(9000)),
        ] {
            let result = resolve(input, &[], true).unwrap();
            assert_eq!(result.url, "about:chat?action=ask");
            let rows = suggestions(input, false, true, 8).unwrap();
            assert!(!rows.to_string().contains("secret"));
            assert!(question(input).unwrap().starts_with("secret"));
        }
        assert!(question("/ask/password").is_none());
    }

    #[test]
    fn bang_before_after_and_middle_of_query() {
        let defaults = default_site_keywords();

        let before = resolve("!w cats", &defaults, true).unwrap();
        assert_eq!(before.url, "https://en.wikipedia.org/w/index.php?search=cats");
        assert_eq!(before.title, "Search Wikipedia for cats");

        let after = resolve("cats !yt", &defaults, true).unwrap();
        assert_eq!(
            after.url,
            "https://www.youtube.com/results?search_query=cats"
        );
        assert_eq!(after.title, "Search YouTube for cats");

        let middle = resolve("cats !yt and dogs", &defaults, true).unwrap();
        assert_eq!(
            middle.url,
            "https://www.youtube.com/results?search_query=cats%20and%20dogs"
        );

        let bundled_before = resolve("!imdb dune", &defaults, true).unwrap();
        assert_eq!(
            bundled_before.url,
            "https://www.imdb.com/find?s=all&q=dune"
        );
        assert_eq!(bundled_before.title, "Search IMDB for dune");

        let bundled_after = resolve("dune !imdb", &defaults, true).unwrap();
        assert_eq!(bundled_after, bundled_before);
    }

    #[test]
    fn bang_alone_opens_domain_for_bundled_and_returns_none_for_site_keyword() {
        let defaults = default_site_keywords();

        let alone = resolve("!imdb", &defaults, true).unwrap();
        assert_eq!(alone.url, "https://www.imdb.com");
        assert_eq!(alone.title, "Open IMDB");

        // When a bang is also an owner site keyword, bare `!keyword` without a query returns None
        // (matching Epoch Browser's `wave2-keys.js`).
        assert_eq!(resolve("!yt", &defaults, true), None);

        // Without owner site keywords, `!yt` alone opens YouTube's domain via bundled bangs.
        let empty: Vec<SiteKeyword> = Vec::new();
        let yt_alone = resolve("!yt", &empty, true).unwrap();
        assert_eq!(yt_alone.url, "https://www.youtube.com");
        assert_eq!(yt_alone.title, "Open YouTube");
    }

    #[test]
    fn unknown_bang_returns_none() {
        let defaults = default_site_keywords();
        assert_eq!(resolve("!not-a-known-epoch-bang cats", &defaults, true), None);
        assert_eq!(resolve("cats !unknown", &defaults, true), None);
        assert_eq!(resolve("!", &defaults, true), None);
    }

    #[test]
    fn trigger_case_is_insensitive() {
        let empty: Vec<SiteKeyword> = Vec::new();
        let gh = resolve("!GITHUB cats", &empty, true).unwrap();
        assert_eq!(gh.url, "https://github.com/search?q=cats");
        assert_eq!(gh.title, "Search GitHub for cats");

        let defaults = default_site_keywords();
        let yt = resolve("YT cats", &defaults, true).unwrap();
        assert_eq!(yt.url, "https://www.youtube.com/results?search_query=cats");
    }

    #[test]
    fn query_encoding_handles_special_chars_non_ascii_and_plus_bangs() {
        let defaults = default_site_keywords();

        let encoded = resolve("YT café & tea #1 100%/$&", &defaults, true).unwrap();
        assert_eq!(
            encoded.url,
            "https://www.youtube.com/results?search_query=caf%C3%A9%20%26%20tea%20%231%20100%25%2F%24%26"
        );

        let bang_encoded = resolve("!imdb café & tea #1 100%", &defaults, true).unwrap();
        assert_eq!(
            bang_encoded.url,
            "https://www.imdb.com/find?s=all&q=caf%C3%A9%20%26%20tea%20%231%20100%25"
        );

        let plus_bang = resolve("!bunpro red fox", &defaults, true).unwrap();
        assert!(plus_bang.url.ends_with("red+fox"));
    }

    #[test]
    fn address_or_word_containing_exclamation_returns_none() {
        let defaults = default_site_keywords();
        for text in [
            "https://example.test/?q=!imdb",
            "https://example.test/?q=cats !yt",
            "http://example.test/!w",
            "example.com/!w",
            "example.com/?q=!imdb",
            "example.com/#!w",
            "example.com:8080/!w",
            "cats!yt",
            "about:settings",
        ] {
            assert_eq!(resolve(text, &defaults, true), None, "input: {text}");
        }
    }

    #[test]
    fn site_keyword_with_and_without_query_and_owner_override() {
        let custom = validate_site_keywords(&[
            SiteKeyword {
                keyword: "docs".into(),
                template: "https://docs.test/search?q=%s".into(),
            },
            SiteKeyword {
                keyword: "imdb".into(),
                template: "https://owner.test/%s".into(),
            },
            SiteKeyword {
                keyword: "maps".into(),
                template: "https://www.google.com/maps/search/%s".into(),
            },
        ])
        .unwrap();

        let hit = resolve("docs rust borrow", &custom, true).unwrap();
        assert_eq!(hit.url, "https://docs.test/search?q=rust%20borrow");
        assert_eq!(hit.title, "Search docs.test for rust borrow");

        // Site keyword without query returns None.
        assert_eq!(resolve("docs", &custom, true), None);
        assert_eq!(resolve("docs   ", &custom, true), None);

        // Ordinary word that is also a site keyword typed alone returns None.
        assert_eq!(resolve("maps", &custom, true), None);

        // Owner site keyword overrides bundled bang.
        assert_eq!(
            resolve("!imdb dune", &custom, true).unwrap().url,
            "https://owner.test/dune"
        );
        assert_eq!(
            resolve("imdb dune", &custom, true).unwrap().url,
            "https://owner.test/dune"
        );
    }

    #[test]
    fn slash_commands_match_exact_and_reject_unknown_or_paths() {
        let defaults = default_site_keywords();
        let platform = Platform::current();
        for (command, expected_url, expected_title) in SLASH_COMMANDS {
            if !platform.command_visible(expected_url) {
                assert_eq!(resolve(command, &defaults, true), None);
                continue;
            }
            let hit = resolve(command, &defaults, true).unwrap();
            assert_eq!(hit.url, *expected_url);
            assert_eq!(hit.title, *expected_title);

            let upper = resolve(&command.to_ascii_uppercase(), &defaults, true).unwrap();
            assert_eq!(upper.url, *expected_url);
        }

        // Unknown slash commands, commands with extra args, and file paths return None.
        for text in [
            "/",
            "/unknown",
            "/neww",
            "/new !yt",
            "/yt cats",
            "/settings extra",
            "/tmp/index.html",
            "/Users/alice/notes.md",
            "/etc/hosts",
        ] {
            assert_eq!(resolve(text, &defaults, true), None, "input: {text}");
        }
    }

    #[test]
    fn bangs_switched_off_disables_bangs_but_keeps_site_keywords_and_commands() {
        let defaults = default_site_keywords();

        assert_eq!(resolve("!w cats", &defaults, false), None);
        assert_eq!(resolve("cats !w", &defaults, false), None);
        assert_eq!(resolve("!imdb dune", &defaults, false), None);
        assert_eq!(resolve("!imdb", &defaults, false), None);

        // Bare site keywords and slash commands still work when bangs are off.
        assert_eq!(
            resolve("w cats", &defaults, false).unwrap().url,
            "https://en.wikipedia.org/w/index.php?search=cats"
        );
        assert_eq!(
            resolve("/settings", &defaults, false).unwrap().url,
            "about:settings"
        );
    }

    #[test]
    fn plain_text_and_plain_addresses_return_none() {
        let defaults = default_site_keywords();
        for text in [
            "",
            "   ",
            "cats",
            "hello world",
            "setup.py",
            "example.com",
            "https://example.com/path?q=1",
            "http://localhost:8080",
            "imdb dune",
        ] {
            assert_eq!(resolve(text, &defaults, true), None, "input: {text}");
        }
    }

    #[test]
    fn site_keyword_validation_rejects_invalid_entries() {
        let bad_cases = [
            ("", "https://x.test/%s"),
            ("/new", "https://x.test/%s"),
            ("!yt", "https://x.test/%s"),
            ("a b", "https://x.test/%s"),
            ("1abc", "https://x.test/%s"),
            ("yt", "http://x.test/%s"),
            ("yt", "javascript:%s"),
            ("yt", "https://u:p@x.test/%s"),
            ("yt", "https://x.test/%s/%s"),
            ("yt", "https://x.test/no-placeholder"),
            ("yt", "https://x.test/\n%s"),
            ("yt", "https://%s.example.test/"),
            ("yt", "https://x.test:notaport/%s"),
        ];
        for (keyword, template) in bad_cases {
            let err = validate_site_keywords(&[SiteKeyword {
                keyword: keyword.into(),
                template: template.into(),
            }]);
            assert!(
                err.is_err(),
                "expected rejection for keyword={keyword:?} template={template:?}"
            );
        }

        // Duplicate keyword is rejected.
        let dup = vec![
            SiteKeyword {
                keyword: "docs".into(),
                template: "https://a.test/%s".into(),
            },
            SiteKeyword {
                keyword: "DOCS".into(),
                template: "https://b.test/%s".into(),
            },
        ];
        assert!(validate_site_keywords(&dup).is_err());

        // More than 64 keywords is rejected.
        let too_many: Vec<SiteKeyword> = (0..65)
            .map(|i| SiteKeyword {
                keyword: format!("k{i}"),
                template: "https://x.test/%s".into(),
            })
            .collect();
        assert!(validate_site_keywords(&too_many).is_err());
    }
}
