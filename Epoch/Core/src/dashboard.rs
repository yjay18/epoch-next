/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local dashboards. One bounded, revisioned catalog per profile. No refresh
//! thread or background timer. A focus session is represented by its deadline.

use crate::{
    notes, page_context,
    storage::{Store, read_bytes},
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use std::time::{SystemTime, UNIX_EPOCH};
use uuid::Uuid;

mod activity;
mod browser;
mod clocks;
mod focus;
mod inbox;
mod shortcuts;
pub(crate) mod watch;

const FILE: &str = "dashboards.json";
const MAX_BYTES: usize = 1024 * 1024;
const MAX_BOARDS: usize = 12;
const MAX_TASKS: usize = 100;
const MAX_LINKS: usize = 24;
const BUILTINS: [&str; 3] = ["work", "personal", "studio"];
const MINUTES: [u64; 7] = [5, 15, 25, 45, 50, 60, 90];

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
pub(crate) fn valid_id(id: &str) -> bool {
    id.len() == 32 && id.bytes().all(|c| c.is_ascii_hexdigit())
}
fn invalid(message: &str) -> io::Error {
    io::Error::other(message)
}
fn corrupt() -> io::Error {
    invalid("Couldn’t read these dashboards")
}
fn text(raw: &str, limit: usize) -> bool {
    !raw.is_empty()
        && raw.trim() == raw
        && raw.encode_utf16().count() <= limit
        && !raw
            .chars()
            .any(|c| c.is_control() || matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'))
}

#[derive(Clone, Copy, PartialEq, Eq, Hash, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Widget {
    Focus,
    Tasks,
    Notes,
    Reading,
    Links,
    Spaces,
    Inbox,
    Watches,
    Insights,
    Clocks,
    Countdown,
    Habits,
    Bookmarks,
    Recent,
    Tabs,
    Downloads,
    Spend,
}

const WIDGETS: [Widget; 17] = [
    Widget::Tasks,
    Widget::Focus,
    Widget::Notes,
    Widget::Reading,
    Widget::Spaces,
    Widget::Links,
    Widget::Inbox,
    Widget::Watches,
    Widget::Insights,
    Widget::Clocks,
    Widget::Countdown,
    Widget::Habits,
    Widget::Bookmarks,
    Widget::Recent,
    Widget::Tabs,
    Widget::Downloads,
    Widget::Spend,
];

#[derive(Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Scene {
    Coast,
    Forest,
    Dusk,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Task {
    id: String,
    label: String,
    done: bool,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Link {
    id: String,
    label: String,
    url: String,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Timer {
    minutes: u64,
    left: u64,
    until: Option<u64>,
}

impl Timer {
    fn new(minutes: u64) -> Self {
        Self {
            minutes,
            left: minutes * 60000,
            until: None,
        }
    }
    fn valid(&self) -> bool {
        (5..=240).contains(&self.minutes)
            && self.left <= self.minutes * 60000
            && self.until.is_none_or(|t| t <= 8_640_000_000_000_000)
    }
    fn remaining(&self, now: u64) -> u64 {
        // A system clock correction may shorten a session, never extend the original time.
        self.until
            .map_or(self.left, |time| time.saturating_sub(now).min(self.left))
    }
    fn state(&self, now: u64) -> Value {
        let left = self.remaining(now);
        let status = if left == 0 {
            "done"
        } else if self.until.is_some() {
            "running"
        } else if left < self.minutes * 60000 {
            "paused"
        } else {
            "ready"
        };
        json!({"minutes":self.minutes,"remaining":left,"status":status})
    }
    fn change(&mut self, p: &Value, now: u64) -> io::Result<()> {
        let left = self.remaining(now);
        match p["command"].as_str() {
            Some("duration") if self.until.is_none() || left == 0 => {
                let minutes = p["minutes"]
                    .as_u64()
                    .filter(|n| (5..=240).contains(n))
                    .ok_or_else(|| invalid("Choose a focus duration"))?;
                *self = Self::new(minutes);
            }
            Some("start") if self.until.is_none() || left == 0 => {
                if left == 0 {
                    *self = Self::new(self.minutes);
                }
                self.until = Some(now.saturating_add(self.left));
            }
            Some("pause") if self.until.is_some() && left > 0 => {
                self.left = left;
                self.until = None;
            }
            Some("reset") => *self = Self::new(self.minutes),
            _ => return Err(invalid("Check the focus timer and try again")),
        }
        Ok(())
    }
}

const HISTORY: usize = 10;

// Layout undo must never revert task edits, quick links or a running timer.
#[derive(Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Layout {
    name: String,
    scene: Scene,
    widgets: Vec<Widget>,
}

fn valid_widgets(widgets: &[Widget]) -> bool {
    !widgets.is_empty()
        && widgets.len() <= WIDGETS.len()
        && widgets.iter().collect::<HashSet<_>>().len() == widgets.len()
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Board {
    id: String,
    revision: String,
    name: String,
    scene: Scene,
    widgets: Vec<Widget>,
    tasks: Vec<Task>,
    links: Vec<Link>,
    timer: Timer,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    history: Vec<Layout>,
    #[serde(default)]
    command: String,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    watches: Vec<watch::Watch>,
    #[serde(default, skip_serializing_if = "clocks::Schedule::empty")]
    schedule: clocks::Schedule,
    #[serde(default, skip_serializing_if = "activity::Activity::empty")]
    activity: activity::Activity,
    #[serde(default, skip_serializing_if = "focus::Plan::empty")]
    plan: focus::Plan,
}

impl Board {
    fn new(key: &str, name: &str, scene: Scene) -> Self {
        // Keep the existing six-card layout. Inbox is also available in the
        // header on every board and can be added as a card in Customize.
        let mut widgets = WIDGETS[..6].to_vec();
        match scene {
            Scene::Coast => {}
            Scene::Forest => widgets.rotate_left(3),
            Scene::Dusk => widgets.rotate_left(2),
        }
        Self {
            id: key.into(),
            name: name.into(),
            scene,
            revision: id(),
            widgets,
            tasks: vec![],
            links: vec![],
            timer: Timer::new(25),
            history: vec![],
            command: String::new(),
            watches: Vec::new(),
            schedule: clocks::Schedule::default(),
            activity: activity::Activity::default(),
            plan: focus::Plan::default(),
        }
    }
    fn valid(&self) -> bool {
        let mut ids = HashSet::new();
        let mut urls = HashSet::new();
        (valid_id(&self.id) || BUILTINS.contains(&self.id.as_str()))
            && valid_id(&self.revision)
            && text(&self.name, 32)
            && self.timer.valid()
            && self.schedule.valid()
            && self.activity.valid()
            && self.plan.valid(&self.timer)
            && watch::valid_list(&self.watches)
            && valid_widgets(&self.widgets)
            && self.history.len() <= HISTORY
            && self
                .history
                .iter()
                .all(|l| text(&l.name, 32) && valid_widgets(&l.widgets))
            && self.tasks.len() <= MAX_TASKS
            && self.links.len() <= MAX_LINKS
            && self
                .tasks
                .iter()
                .all(|t| valid_id(&t.id) && ids.insert(&t.id) && text(&t.label, 240))
            && self.links.iter().all(|l| {
                valid_id(&l.id)
                    && ids.insert(&l.id)
                    && text(&l.label, 64)
                    && urls.insert(&l.url)
                    && page_context::restorable(&l.url).is_some_and(|url| url.as_str() == l.url)
            })
    }
    fn view(&self, now: u64) -> Value {
        json!({"id":self.id,"name":self.name,"revision":self.revision,"scene":self.scene,
            "command":self.command,"undo":self.history.last(),"depth":self.history.len(),
            "watches":self.watches.iter().map(watch::Watch::view).collect::<Vec<_>>(),
            "widgets":self.widgets,"tasks":self.tasks,"links":self.links,
            "timer":self.timer.state(now),"focus":self.plan.summary(),"removable":!BUILTINS.contains(&self.id.as_str())})
    }
    fn remember_layout(&mut self) {
        if self.history.len() == HISTORY {
            self.history.remove(0);
        }
        self.history.push(Layout {
            name: self.name.clone(),
            scene: self.scene,
            widgets: self.widgets.clone(),
        });
    }

    fn change(&mut self, method: &str, p: &Value, now: u64) -> io::Result<()> {
        let bad = || invalid("Check this dashboard and try again");
        match method {
            "layout" => {
                let name = p["name"].as_str().unwrap_or_default().trim();
                if !text(name, 32) {
                    return Err(invalid("Use a name of 1 to 32 characters"));
                }
                let widgets: Vec<Widget> = serde_json::from_value(p["widgets"].clone()).map_err(|_| bad())?;
                if !valid_widgets(&widgets) {
                    return Err(invalid("Choose at least one widget, each only once"));
                }
                let scene = serde_json::from_value(p["scene"].clone()).map_err(|_| bad())?;
                if self.name == name && self.scene == scene && self.widgets == widgets {
                    return Ok(());
                }
                self.remember_layout();
                self.scene = scene;
                self.name = name.into();
                self.widgets = widgets;
            }
            "undoLayout" => {
                let old = self
                    .history
                    .pop()
                    .ok_or_else(|| invalid("No earlier layout to restore"))?;
                self.name = old.name;
                self.scene = old.scene;
                self.widgets = old.widgets;
            }
            "timer" => {
                let before = self.timer.clone();
                self.timer.change(p, now)?;
                self.activity.record(&before, p, now)?;
                self.plan.reset(p["command"] == "start");
            }
            "focusConfigure" | "focusStart" => {
                self.configure_focus(p, now)?;
                if method == "focusStart" {
                    self.change("timer", &json!({"command":"start"}), now)?;
                }
            }
            "habitAdd" | "habitRename" | "habitToggle" | "habitRemove" => {
                self.activity.change(method, p, now)?;
                if method == "habitAdd" && !self.widgets.contains(&Widget::Habits) {
                    self.remember_layout();
                    self.widgets.insert(0, Widget::Habits);
                }
            }
            "clockSet" | "countSet" | "countRemove" => {
                self.schedule.change(method, p, now)?;
                let widget = if method == "clockSet" { Widget::Clocks } else { Widget::Countdown };
                if method != "countRemove" && !self.widgets.contains(&widget) {
                    self.remember_layout();
                    self.widgets.insert(0, widget);
                }
            }
            "addTask" => {
                let label = p["label"].as_str().unwrap_or_default().trim();
                if !text(label, 240) {
                    return Err(invalid("Use up to 240 characters for a task"));
                }
                if self.tasks.len() >= MAX_TASKS {
                    return Err(invalid("Clear completed tasks to make room"));
                }
                self.tasks.push(Task {
                    id: id(),
                    label: label.into(),
                    done: false,
                });
            }
            "check" | "removeTask" | "renameTask" => {
                let index = self.tasks.iter().position(|t| p["item"] == t.id).ok_or_else(bad)?;
                if method == "removeTask" {
                    self.tasks.remove(index);
                }
                if method == "check" {
                    self.tasks[index].done = p["done"].as_bool().ok_or_else(bad)?;
                }
                if method == "renameTask" {
                    let label = p["label"].as_str().unwrap_or_default().trim();
                    if !text(label, 240) {
                        return Err(invalid("Use up to 240 characters for a task"));
                    }
                    self.tasks[index].label = label.into();
                }
            }
            "clearDone" => self.tasks.retain(|t| !t.done),
            "addLink" => {
                if self.links.len() >= MAX_LINKS {
                    return Err(invalid("Keep up to 24 links on a dashboard"));
                }
                let url = page_context::restorable(p["url"].as_str().unwrap_or_default().trim())
                    .ok_or_else(|| invalid("Use a full web address without sign-in details"))?;
                if self.links.iter().any(|l| l.url == url.as_str()) {
                    return Err(invalid("This link is already saved"));
                }
                let label = p["label"].as_str().unwrap_or_default().trim();
                let label = if label.is_empty() {
                    url.host_str().ok_or_else(bad)?
                } else {
                    label
                };
                if !text(label, 64) {
                    return Err(invalid("Use up to 64 characters for the link name"));
                }
                self.links.push(Link {
                    id: id(),
                    label: label.into(),
                    url: url.into(),
                });
            }
            "removeLink" => {
                let index = self.links.iter().position(|l| p["item"] == l.id).ok_or_else(bad)?;
                self.links.remove(index);
            }
            _ => return Err(bad()),
        }
        Ok(())
    }
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Catalog {
    version: u8,
    boards: Vec<Board>,
}

impl Catalog {
    fn read(store: &Store) -> io::Result<Self> {
        let mut catalog: Self = if let Some(raw) = read_bytes(store, FILE, MAX_BYTES).map_err(|_| corrupt())? {
            serde_json::from_slice(&raw).map_err(|_| corrupt())?
        } else {
            Self {
                version: 1,
                boards: vec![
                    Board::new("work", "Work", Scene::Coast),
                    Board::new("personal", "Personal", Scene::Forest),
                    Board::new("studio", "Studio", Scene::Dusk),
                ],
            }
        };
        catalog.validate()?;
        catalog.update_commands();
        Ok(catalog)
    }
    fn validate(&self) -> io::Result<()> {
        let mut ids = HashSet::new();
        let mut names = HashSet::new();
        if self.version != 1
            || self.boards.len() > MAX_BOARDS
            || self.boards.iter().map(|b| b.watches.len()).sum::<usize>() > watch::MAX
            || self.boards.iter().any(|b| !b.valid() || !ids.insert(b.id.as_str()))
            || BUILTINS.iter().any(|id| !ids.contains(id))
        {
            return Err(corrupt());
        }
        if self.boards.iter().any(|b| !names.insert(b.name.to_lowercase())) {
            return Err(invalid("Choose a different dashboard name"));
        }
        Ok(())
    }
    fn view(&self, index: usize, now: u64) -> Value {
        let list = self
            .boards
            .iter()
            .map(|b| json!({"id":b.id,"name":b.name,"scene":b.scene,"command":b.command}))
            .collect::<Vec<_>>();
        json!({"ok":true,"boards":list,"board":self.boards[index].view(now),"widgets":WIDGETS,"defaults":&WIDGETS[..6],"durations":MINUTES,"full":list.len()>=MAX_BOARDS})
    }
}

#[derive(Default)]
pub(crate) struct Dashboards {
    catalog: Option<Catalog>,
    inbox: inbox::Inbox,
    drafts: shortcuts::Drafts,
    checks: watch::Checks,
}

impl Dashboards {
    pub(crate) fn call(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        let now = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_millis() as u64;
        if method.starts_with("inbox") || method == "capturePage" {
            return self.inbox.call(store, method, p, now);
        }
        if method == "route" || method == "takeDraft" {
            return self.command(store, method, p);
        }
        if method.starts_with("watch") {
            return self.watch(store, method, p, now);
        }
        if matches!(method, "focusState" | "focusMatch" | "focusAllow" | "focusEnd") {
            return self.native_focus(store, method, p, now);
        }
        if method == "browserRows" {
            return browser::rows(p, now);
        }
        let catalog = self.catalog(store)?;
        let index = catalog.boards.iter().position(|b| p["id"] == b.id);
        if method == "get" {
            return Ok(catalog.view(index.unwrap_or_default(), now));
        }
        let mut index = index.ok_or_else(|| invalid("Dashboard was removed"))?;
        let board = &catalog.boards[index];
        if p["revision"] != board.revision {
            return Err(invalid("Dashboard changed in another tab. Refresh and try again."));
        }
        if matches!(method, "clockRead" | "clockZones") {
            return board.schedule.read(method, p, now);
        }
        if method == "activity" {
            return board.activity.read(&board.timer, now);
        }
        if method == "focusRead" {
            return Ok(board.plan.settings(&board.timer, now));
        }
        if method == "browserAllowed" {
            return browser::permit(board, p);
        }
        if (method == "focusStart" || method == "timer" && p["command"] == "start")
            && let Some(other) = catalog.current_focus(now)
            && other != index
        {
            let name = &catalog.boards[other].name;
            return Err(invalid(&format!("Pause the timer on {name} first. Use /focus to get there.")));
        }
        if method == "note" {
            let raw = p["text"].as_str().unwrap_or_default().trim();
            if raw.is_empty() || raw.contains('\0') || raw.len() > 16384 {
                return Err(invalid("Enter a short note"));
            }
            let title = raw
                .lines()
                .next()
                .unwrap_or("")
                .replace(['\\', '/'], " ")
                .chars()
                .filter(|c| !c.is_control())
                .take(70)
                .collect::<String>();
            let title = match title.trim() {
                "" | "." | ".." => "Quick note",
                text => text,
            };
            let reply = notes::call(store, "create", &json!({"title":title,"markdown":raw}))?;
            return Ok(json!({"ok":true,"id":reply["doc"]["id"]}));
        }
        let mut next = catalog.clone();
        match method {
            "create" => {
                if next.boards.len() >= MAX_BOARDS {
                    return Err(invalid("Keep up to 12 dashboards"));
                }
                let name = p["name"].as_str().unwrap_or_default().trim();
                if !text(name, 32) {
                    return Err(invalid("Use a name of 1 to 32 characters"));
                }
                let scene = serde_json::from_value(p["scene"].clone()).map_err(|_| invalid("Choose a scene"))?;
                let mut created = Board::new(&id(), name, scene);
                if let Some(request) = p.get("widgets") {
                    let widgets: Vec<Widget> =
                        serde_json::from_value(request.clone()).map_err(|_| invalid("Choose valid widgets"))?;
                    if !valid_widgets(&widgets) {
                        return Err(invalid("Choose at least one widget, each only once"));
                    }
                    created.widgets = widgets;
                }
                next.boards.push(created);
                index = next.boards.len() - 1;
            }
            "remove" if !BUILTINS.contains(&board.id.as_str()) => {
                next.boards.remove(index);
                index = 0;
            }
            _ => {
                next.boards[index].change(method, p, now)?;
                next.boards[index].revision = id();
            }
        }
        if matches!(method, "create" | "remove" | "layout" | "undoLayout") {
            next.update_commands();
        }
        self.save(store, next, index, now)
    }

    pub(crate) fn insight_boards(&mut self, store: &Store) -> io::Result<Value> {
        let catalog = self.catalog(store)?;
        Ok(json!({"ok":true,"boards":catalog.boards.iter().map(|b| {
            json!({"id":b.id,"name":b.name,"revision":b.revision})
        }).collect::<Vec<_>>()}))
    }

    pub(crate) fn place_insights(&mut self, store: &Store, target: &str, revision: &str, now: u64) -> io::Result<()> {
        let catalog = self.catalog(store)?;
        let index = catalog.boards.iter().position(|b| b.id == target && b.revision == revision)
            .ok_or_else(|| invalid("Dashboard changed in another tab."))?;
        if catalog.boards[index].widgets.contains(&Widget::Insights) {
            return Ok(());
        }
        let mut next = catalog.clone();
        let board = &mut next.boards[index];
        board.remember_layout();
        board.widgets.insert(0, Widget::Insights);
        board.revision = id();
        self.save(store, next, index, now)?;
        Ok(())
    }

    fn save(&mut self, store: &Store, next: Catalog, index: usize, now: u64) -> io::Result<Value> {
        next.validate()?;
        let bytes = serde_json::to_vec(&next)?;
        if bytes.len() > MAX_BYTES {
            return Err(invalid("Dashboards are full"));
        }
        store.write_bytes_no_backup(FILE, &bytes)?;
        let result = next.view(index, now);
        self.catalog = Some(next);
        Ok(result)
    }
}

// The widget only needs a few titles. Look at modification times first and
// decode one recent file at a time. Never load the full Notes revision history
// into an index (or return Markdown, attachments or deleted titles to Home).
pub(crate) fn recent_notes(store: &Store) -> io::Result<Value> {
    let dir = store.resolve("docs")?;
    let mut files = vec![];
    if dir.try_exists()? {
        for entry in std::fs::read_dir(dir)?.take(4096) {
            let entry = entry?;
            let file = entry.file_name();
            let Some(name) = file.to_str() else { continue };
            let Some(id) = name.strip_suffix(".json").filter(|s| notes::valid_id(s)) else {
                continue;
            };
            let meta = entry.metadata()?;
            if !meta.is_file() || meta.len() > 4 * 1024 * 1024 {
                continue;
            }
            files.push((meta.modified()?, id.to_owned(), meta.len()));
        }
    }
    files.sort_unstable_by(|a, b| b.cmp(a));
    #[derive(Deserialize)]
    #[serde(rename_all = "camelCase")]
    struct Header {
        id: String,
        title: String,
        updated_at: u64,
        deleted_at: Option<u64>,
    }
    let mut items = vec![];
    let mut budget = 8 * 1024 * 1024;
    for (_, id, size) in files {
        if size > budget {
            continue;
        }
        budget -= size;
        let path = store.resolve(&format!("docs/{id}.json"))?;
        let Ok(header) = serde_json::from_slice::<Header>(&std::fs::read(path)?) else {
            continue;
        };
        if header.id == id && header.deleted_at.is_none() {
            items.push(
                json!({"id":id,"title":header.title.chars().take(200).collect::<String>(),"at":header.updated_at}),
            );
        }
        if items.len() == 4 {
            break;
        }
    }
    Ok(json!({"ok":true,"items":items}))
}

#[cfg(test)]
mod tests {
    use super::*;
    struct Scratch(Store);
    impl Scratch {
        fn new() -> Self {
            Self(Store::new(std::env::temp_dir().join(format!("epoch-board-{}", id()))))
        }
    }
    impl Drop for Scratch {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.0.root());
        }
    }

    fn key(snapshot: &Value) -> Value {
        let board = &snapshot["board"];
        json!({"revision":board["revision"],"id":board["id"]})
    }

    #[test]
    fn aliases_are_local_keep_their_slot_and_do_not_shadow_commands() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let start = d.call(store, "get", &Value::Null).unwrap();
        let mut boards = Vec::new();
        for (name, cmd) in [
            ("Chat", "/chat-2"),
            ("Sea moss", "/sea-moss"),
            ("Sea-moss", "/sea-moss-2"),
            ("🍃", "/board"),
            ("旅 と 海", "/旅-と-海"),
        ] {
            let mut create = key(&start);
            create["name"] = json!(name);
            create["scene"] = json!("dusk");
            create["widgets"] = json!(["inbox", "tasks"]);
            let view = d.call(store, "create", &create).unwrap();
            assert_eq!(view["board"]["command"], cmd);
            assert_eq!(view["board"]["widgets"], create["widgets"]);
            let resolve = json!({"input":cmd,"private":false});
            let address = d.call(store, "route", &resolve).unwrap();
            assert_eq!(
                address["url"],
                format!("about:dashboard?id={}", view["board"]["id"].as_str().unwrap())
            );
            let mut rows = crate::bar::suggestions(cmd, false, true, 1);
            d.suggest(store, cmd, 1, &mut rows);
            assert_eq!(rows.unwrap()[0]["url"], address["url"]);
            assert!(d.call(store, "route", &json!({"input":cmd,"private":true})).is_err());
            boards.push(view);
        }
        assert_eq!(
            d.call(store, "route", &json!({"input":"/chat","private":false}))
                .unwrap()["match"],
            false
        );
        d.call(store, "remove", &key(&boards[1])).unwrap();
        let mut restarted = Dashboards::default();
        let named = restarted
            .call(store, "route", &json!({"input":"/dash Sea-moss","private":false}))
            .unwrap();
        let alias = restarted
            .call(store, "route", &json!({"input":"/SEA-MOSS-2","private":false}))
            .unwrap();
        assert_eq!(alias, named);
        let race = json!({"input":"/sea-moss","private":false});
        assert_eq!(restarted.call(store, "route", &race).unwrap()["match"], false);
        for no in ["/var/log", "/abc.def", "//hello", "/a b", "a/b"] {
            assert!(!Dashboards::command_prefix(no));
        }
    }

    #[test]
    fn commands_do_not_publish_name_or_create_without_confirmation() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let input = "/DASH New Orchard";
        assert_eq!(
            crate::bar::resolve(input, &[], false).unwrap().url,
            "about:epoch?action=dashboard"
        );
        let rows = crate::bar::suggestions(input, false, false, 8).unwrap();
        assert!(!rows.to_string().contains("Orchard"));
        assert_eq!(rows[0]["draft"], true);
        assert_eq!(crate::bar::suggestions(input, true, false, 8).unwrap(), json!([]));
        assert!(d.call(store, "route", &json!({"input":input})).is_err());
        let reply = d.call(store, "route", &json!({"input":input,"private":false})).unwrap();
        assert!(!reply.to_string().contains("Orchard"));
        let token = reply["url"]
            .as_str()
            .unwrap()
            .strip_prefix("about:dashboard#new=")
            .unwrap();
        let payload = json!({"token":token});
        assert_eq!(d.call(store, "takeDraft", &payload).unwrap()["name"], "Orchard");
        assert!(d.call(store, "takeDraft", &payload).is_err());
        let oversized = format!("/dash new {}", "x".repeat(4500));
        assert!(crate::bar::resolve(&oversized, &[], false).is_some());
        assert!(
            d.call(store, "route", &json!({"input":oversized,"private":false}))
                .is_err()
        );
        assert!(!store.root().exists());
    }

    #[test]
    fn ten_undos_preserve_other_data_after_restart() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let mut view = d.call(store, "get", &Value::Null).unwrap();
        for i in 1..=12 {
            let mut fields = key(&view);
            fields["name"] = json!(format!("Edition {i}"));
            fields["scene"] = json!("forest");
            fields["widgets"] = json!(["focus", "links"]);
            view = d.call(store, "layout", &fields).unwrap();
            assert_eq!(view["board"]["depth"], i.min(10));
        }
        let mut add = key(&view);
        add["label"] = json!("Keep this");
        view = d.call(store, "addTask", &add).unwrap();
        let mut start = key(&view);
        start["command"] = json!("start");
        view = d.call(store, "timer", &start).unwrap();
        let mut restarted = Dashboards::default();
        for expected in (2..12).rev() {
            let last = key(&view);
            view = restarted.call(store, "undoLayout", &last).unwrap();
            assert_eq!(view["board"]["name"], format!("Edition {expected}"));
            assert_eq!(view["board"]["tasks"][0]["label"], "Keep this");
            assert_eq!(view["board"]["timer"]["status"], "running");
            assert!(restarted.call(store, "undoLayout", &last).is_err());
        }
        assert!(view["board"]["undo"].is_null());
        assert!(restarted.call(store, "undoLayout", &key(&view)).is_err());
    }

    #[cfg(unix)]
    #[test]
    fn symlinked_board_catalog_is_rejected() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let bytes = serde_json::to_vec(&Catalog::read(store).unwrap()).unwrap();
        store.write_bytes_no_backup("other.json", &bytes).unwrap();
        std::os::unix::fs::symlink(store.resolve("other.json").unwrap(), store.resolve(FILE).unwrap()).unwrap();
        assert!(Catalog::read(store).is_err());
    }

    #[test]
    fn opening_is_lazy_and_task_updates_are_revisioned_and_durable() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let start = d.call(store, "get", &json!({})).unwrap();
        assert_eq!(start["boards"].as_array().unwrap().len(), 3);
        assert!(start["board"]["tasks"].as_array().unwrap().is_empty());
        assert!(!store.root().exists());
        let mut request = key(&start);
        request["label"] = json!("Map the coast");
        let next = d.call(store, "addTask", &request).unwrap();
        assert!(d.call(store, "addTask", &request).is_err());
        let mut check = key(&next);
        check["item"] = next["board"]["tasks"][0]["id"].clone();
        check["done"] = json!(true);
        let done = d.call(store, "check", &check).unwrap();
        let mut restarted = Dashboards::default();
        let saved = restarted.call(store, "get", &json!({"id":"work"})).unwrap();
        assert_eq!(saved["board"]["tasks"][0]["done"], true);
        let personal = d.call(store, "get", &json!({"id":"personal"})).unwrap();
        assert_eq!(personal["board"]["tasks"], json!([]));
        assert_eq!(
            d.call(store, "clearDone", &key(&done)).unwrap()["board"]["tasks"],
            json!([])
        );
    }

    #[test]
    fn controls_validate_sources_and_a_malformed_file_cannot_overwrite_the_catalog() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let start = d.call(store, "get", &json!({})).unwrap();
        let mut p = key(&start);
        for url in [
            "not a url",
            "file:///etc/passwd",
            "data:text/plain,x",
            "https://x:p@site.test/",
            "https://share.test/?token=secret",
        ] {
            p["url"] = json!(url);
            assert!(d.call(store, "addLink", &p).is_err(), "{url}");
        }
        p["url"] = json!("https://example.test/books");
        let saved = d.call(store, "addLink", &p).unwrap();
        assert_eq!(saved["board"]["links"][0]["label"], "example.test");
        let mut p = key(&saved);
        p["url"] = json!("https://example.test/books");
        assert!(d.call(store, "addLink", &p).is_err());
        let mut raw = store.read_json(FILE).unwrap().unwrap();
        raw["boards"][0]["links"][0]["url"] = json!("javascript:alert(1)");
        store
            .write_bytes_no_backup(FILE, &serde_json::to_vec(&raw).unwrap())
            .unwrap();
        let mut clean = Dashboards::default();
        assert!(clean.call(store, "get", &json!({})).is_err());
        assert_eq!(store.read_json(FILE).unwrap().unwrap(), raw);
    }

    #[test]
    fn timer_uses_a_deadline_handles_pause_restoration_and_clock_changes() {
        let mut timer = Timer::new(25);
        timer.change(&json!({"command":"duration","minutes":5}), 0).unwrap();
        timer.change(&json!({"command":"start"}), 5000).unwrap();
        assert_eq!(timer.remaining(0), 300000);
        assert!(timer.change(&json!({"command":"start"}), 8000).is_err());
        timer.change(&json!({"command":"pause"}), 15000).unwrap();
        assert_eq!(timer.state(100000)["remaining"], 290000);
        let mut restored: Timer = serde_json::from_value(serde_json::to_value(timer).unwrap()).unwrap();
        restored.change(&json!({"command":"start"}), 110000).unwrap();
        assert_eq!(restored.state(399999)["status"], "running");
        assert_eq!(restored.state(400000)["status"], "done");
        restored.change(&json!({"command":"start"}), 420000).unwrap();
        assert_eq!(restored.remaining(420000), 300000);
        restored.change(&json!({"command":"reset"}), 430000).unwrap();
        assert_eq!(restored.state(0)["status"], "ready");
    }

    #[test]
    fn widget_layout_and_user_boards_survive_restart_and_require_valid_unique_ids() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let start = d.call(store, "get", &Value::Null).unwrap();
        let mut p = key(&start);
        p["name"] = json!("Work");
        p["scene"] = json!("dusk");
        assert!(d.call(store, "create", &p).is_err());
        assert!(d.call(store, "remove", &p).is_err());
        p["name"] = json!("Fieldwork");
        let created = d.call(store, "create", &p).unwrap();
        let mut p = key(&created);
        p["name"] = json!("Low tide");
        p["scene"] = json!("forest");
        for widgets in [json!([]), json!(["focus", "focus"]), json!(["code"])] {
            p["widgets"] = widgets;
            assert!(d.call(store, "layout", &p).is_err());
        }
        p["widgets"] = json!(["spaces", "notes", "reading"]);
        let saved = d.call(store, "layout", &p).unwrap();
        let mut fresh = Dashboards::default();
        assert_eq!(fresh.call(store, "get", &p).unwrap()["board"], saved["board"]);
        assert_eq!(
            d.call(store, "remove", &key(&saved)).unwrap()["boards"]
                .as_array()
                .unwrap()
                .len(),
            3
        );
    }

    #[test]
    fn note_sources_exclude_content_trash_and_orphan_names() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let mut p = key(&d.call(store, "get", &Value::Null).unwrap());
        p["text"] = json!("A small thought / today\nprivate note body");
        let note = d.call(store, "note", &p).unwrap();
        let list = recent_notes(store).unwrap();
        assert_eq!(list["items"][0]["id"], note["id"]);
        assert!(!list.to_string().contains("private note body"));
        let path = format!("docs/{}.json", note["id"].as_str().unwrap());
        let mut row = store.read_json(&path).unwrap().unwrap();
        row["deletedAt"] = json!(1);
        store
            .write_bytes_no_backup(&path, &serde_json::to_vec(&row).unwrap())
            .unwrap();
        assert_eq!(recent_notes(store).unwrap()["items"], json!([]));
    }

    #[test]
    fn failed_writes_leave_the_live_revision_and_tasks_unchanged() {
        let scratch = Scratch::new();
        let store = &scratch.0;
        let mut d = Dashboards::default();
        let start = d.call(store, "get", &Value::Null).unwrap();
        let mut p = key(&start);
        p["label"] = json!("Keep this");
        std::fs::create_dir_all(store.root().join(FILE)).unwrap();
        assert!(d.call(store, "addTask", &p).is_err());
        assert_eq!(d.call(store, "get", &Value::Null).unwrap(), start);
    }
}
