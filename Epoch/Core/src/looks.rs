/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Native Epoch Next Looks. A theme is data, never a style sheet or a program.
//! Normalize only the sRGB tokens we use and derive a contrast-checked
//! palette shared by the browser frame and trusted Epoch Next pages.

mod color;
mod palette;
mod schedule;

use crate::storage::{Store, read_bytes};
use color::Color;
pub(crate) use color::contrast_rgb;
use jiff::{Timestamp, Zoned, tz::TimeZone};
use palette::{Pair, Tokens};
use schedule::Schedule;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{BTreeMap, HashSet};
use std::io;
use std::sync::LazyLock;
use uuid::Uuid;

const PATH: &str = "looks.json";
const MAX_LOCAL: usize = 24;
const MAX_BYTES: usize = 128 * 1024;
const MAX_IMPORT: usize = 32 * 1024;

fn bad(message: &str) -> io::Error {
    io::Error::other(message)
}
fn stale() -> io::Error {
    bad("Looks changed in another tab. Reopen Looks to try again.")
}
fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
fn valid_id(id: &str) -> bool {
    id.len() == 32 && id.bytes().all(|c| c.is_ascii_hexdigit())
}

// Only the built-in materials vary control geometry. Imported themes can
// supply colors, never arbitrary style or layout values.
fn radius(key: &str) -> u8 {
    match key {
        "ink" | "phosphor" => 3,
        "instrument" => 6,
        "smoked" => 9,
        _ => 8,
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default, Serialize, Deserialize)]
#[serde(rename_all = "lowercase")]
enum Mode {
    #[default]
    Auto,
    Light,
    Dark,
    Schedule,
}

#[derive(Clone, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Adjust {
    accent: Option<Color>,
    tint: Option<Color>,
    strength: u8,
}

impl Adjust {
    fn validate(&self) -> io::Result<()> {
        if self.strength > 20 {
            return Err(bad("Tint must be between 0 and 20 percent"));
        }
        Ok(())
    }
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Look {
    name: String,
    palette: Pair,
}

impl Look {
    fn imported(title: &str, text: &str) -> io::Result<Self> {
        if text.len() > MAX_IMPORT {
            return Err(bad("Use a theme up to 32 KiB"));
        }
        let v: Value = serde_json::from_str(text).map_err(|_| bad("Paste an Epoch Browser theme’s tokens.json"))?;
        let scheme = v["color-scheme"]
            .as_str()
            .filter(|s| matches!(*s, "light" | "dark"))
            .ok_or_else(|| bad("Choose light or dark for color-scheme"))?;
        let mut palette = starter("classic").ok_or_else(stale)?.palette.clone();
        let other = if scheme == "light" { "dark" } else { "light" };
        if !v["modes"].is_null() && !v["modes"].is_object() {
            return Err(bad("Check the theme’s color modes"));
        }
        // A one-sided local look uses Epoch Next's classic colors on the other side.
        if scheme == "light" || v["modes"].get(other).is_some() {
            palette.light = Tokens::from_theme(&v, false)?;
        }
        if scheme == "dark" || v["modes"].get(other).is_some() {
            palette.dark = Tokens::from_theme(&v, true)?;
        }
        let look = Self {
            name: title.trim().to_owned(),
            palette,
        };
        look.validate()?;
        Ok(look)
    }

    fn validate(&self) -> io::Result<()> {
        if self.name.is_empty()
            || self.name.chars().count() > 40
            || self
                .name
                .chars()
                .any(|c| c.is_control() || matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'))
        {
            return Err(bad("Choose a name up to 40 characters"));
        }
        self.palette.validate()
    }

    fn swatch(&self, key: &str, adjust: &Adjust, custom: bool) -> Value {
        json!({"id":key,"name":self.name,"custom":custom,"radius":radius(key),"adjust":adjust,"colors":self.palette.render(adjust)})
    }
}

// These are Epoch Next's original local starter token files. Consume the same
// subset as an imported look so free-form CSS, fonts and capabilities
// never become part of a native active theme.
static STARTERS: LazyLock<Vec<(&str, Look)>> = LazyLock::new(|| {
    let mut list = vec![];
    for (key, name, light, dark) in [
        (
            "classic",
            "Classic",
            include_str!("looks/light.json"),
            include_str!("looks/dark.json"),
        ),
        (
            "instrument",
            "Instrument",
            include_str!("looks/instrument.json"),
            include_str!("looks/instrument.json"),
        ),
        (
            "smoked",
            "Smoked",
            include_str!("looks/smoked.json"),
            include_str!("looks/smoked.json"),
        ),
        (
            "ink",
            "Ink",
            include_str!("looks/ink.json"),
            include_str!("looks/ink.json"),
        ),
        (
            "phosphor",
            "Phosphor",
            include_str!("looks/phosphor.json"),
            include_str!("looks/phosphor.json"),
        ),
    ] {
        if let Ok(palette) = Pair::bundled(light, dark) {
            list.push((
                key,
                Look {
                    name: name.into(),
                    palette,
                },
            ));
        }
    }
    list
});

fn starter(key: &str) -> Option<&'static Look> {
    STARTERS.iter().find(|(k, _)| *k == key).map(|(_, v)| v)
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Book {
    revision: String,
    selected: Option<String>,
    mode: Mode,
    #[serde(default)]
    schedule: Schedule,
    adjustments: BTreeMap<String, Adjust>,
    local: BTreeMap<String, Look>,
}

impl Default for Book {
    fn default() -> Self {
        Self {
            revision: id(),
            selected: None,
            mode: Mode::Auto,
            schedule: Schedule::default(),
            adjustments: BTreeMap::new(),
            local: BTreeMap::new(),
        }
    }
}

impl Book {
    fn read(store: &Store) -> io::Result<Self> {
        let Some(bytes) = read_bytes(store, PATH, MAX_BYTES)? else {
            return Ok(Self::default());
        };
        let book: Self = serde_json::from_slice(&bytes).map_err(|_| bad("Couldn’t open this profile’s looks"))?;
        book.validate()?;
        Ok(book)
    }

    fn look(&self, key: &str) -> io::Result<&Look> {
        starter(key)
            .or_else(|| self.local.get(key))
            .ok_or_else(|| bad("Choose an available look"))
    }

    fn validate(&self) -> io::Result<()> {
        if !valid_id(&self.revision)
            || self.local.len() > MAX_LOCAL
            || self.adjustments.len() > MAX_LOCAL + STARTERS.len()
        {
            return Err(bad("Keep up to 24 imported looks"));
        }
        if let Some(selected) = self.selected.as_deref() {
            self.look(selected)?;
        }
        self.schedule.validate(self)?;
        let mut names = STARTERS
            .iter()
            .map(|(_, l)| l.name.to_lowercase())
            .collect::<HashSet<_>>();
        for (key, look) in &self.local {
            if !valid_id(key) || !names.insert(look.name.to_lowercase()) {
                return Err(bad("Choose a different look name"));
            }
            look.validate()?;
        }
        for (key, values) in &self.adjustments {
            self.look(key)?;
            values.validate()?;
        }
        Ok(())
    }

    fn snapshot(&self, undo: bool, clock: &Zoned) -> Value {
        let mut cards = vec![];
        for (key, look) in STARTERS.iter() {
            cards.push(look.swatch(key, self.adjustments.get(*key).unwrap_or(&Adjust::default()), false));
        }
        for (key, look) in &self.local {
            cards.push(look.swatch(key, self.adjustments.get(key).unwrap_or(&Adjust::default()), true));
        }
        let now = self.schedule.at(clock).ok().map(|active| active.display());
        json!({"ok":true,"selected":self.selected,"mode":self.mode,"revision":self.revision,"looks":cards,"undo":undo,
            "schedule":self.schedule,"now":now,"scheduleLimit":schedule::LIMIT})
    }

    fn frame_at(&self, now: impl FnOnce() -> Zoned) -> io::Result<Value> {
        let Some(key) = self.selected.as_deref() else {
            return Ok(json!({"ok":true,"active":false}));
        };
        let active = (self.mode == Mode::Schedule).then(|| self.schedule.at(&now())).transpose()?;
        let key = active.as_ref().and_then(|rule| rule.key).unwrap_or(key);
        let mode = active.as_ref().map_or(self.mode, |rule| rule.mode);
        let wake = active.and_then(|rule| rule.wake);
        let look = self.look(key)?;
        let colors = look
            .palette
            .render(self.adjustments.get(key).unwrap_or(&Adjust::default()));
        let material = if starter(key).is_some() { key } else { "classic" };
        Ok(json!({"ok":true,"active":true,"mode":mode,"material":material,"radius":radius(key),"colors":colors,
            "key":key,"wake":wake}))
    }

    fn preview(&self, p: &Value, clock: &Zoned) -> io::Result<Value> {
        let key = p["id"].as_str().ok_or_else(stale)?;
        let adjust: Adjust =
            serde_json::from_value(p["adjust"].clone()).map_err(|_| bad("Check your accent and tint"))?;
        adjust.validate()?;
        let look = self.look(key)?;
        let colors = look.palette.render(&adjust);
        let now = if p["mode"] == "schedule" {
            Some(Schedule::read(self, &p["schedule"])?.at(clock)?.display())
        } else {
            None
        };
        Ok(json!({"ok":true,"colors":colors,"now":now}))
    }

    fn change(&mut self, method: &str, p: &Value) -> io::Result<()> {
        match method {
            "apply" => {
                let key = p["id"].as_str().ok_or_else(stale)?;
                self.look(key)?;
                let adjust: Adjust =
                    serde_json::from_value(p["adjust"].clone()).map_err(|_| bad("Check your accent and tint"))?;
                adjust.validate()?;
                self.selected = Some(key.to_owned());
                self.mode = serde_json::from_value(p["mode"].clone()).map_err(|_| bad("Choose a color mode"))?;
                if self.mode == Mode::Schedule {
                    self.schedule = Schedule::read(self, &p["schedule"])?;
                }
                self.adjustments.insert(key.to_owned(), adjust);
            }
            "install" => {
                let look = Look::imported(p["name"].as_str().unwrap_or(""), p["tokens"].as_str().unwrap_or(""))?;
                self.local.insert(id(), look);
            }
            "remove" => {
                let key = p["id"].as_str().ok_or_else(stale)?;
                if self.local.remove(key).is_none() {
                    return Err(bad("Only an imported look can be removed"));
                }
                self.adjustments.remove(key);
                self.schedule.forget(key);
                if self.selected.as_deref() == Some(key) {
                    self.selected = None;
                    self.mode = Mode::Auto;
                }
            }
            "reset" => {
                self.selected = None;
                self.mode = Mode::Auto;
                self.schedule = Schedule::default();
            }
            _ => return Err(stale()),
        }
        Ok(())
    }
}

#[derive(Default)]
pub(crate) struct Looks {
    current: Option<Book>,
    undo: Option<Book>,
    zone: Option<TimeZone>,
}

impl Looks {
    pub(crate) fn answer(&mut self, store: &Store, method: &str, data: &str) -> Value {
        self.handle(store, method, data)
            .unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
    }

    fn handle(&mut self, store: &Store, method: &str, data: &str) -> io::Result<Value> {
        if self.current.is_none() {
            self.current = Some(Book::read(store)?);
        }
        let current = self.current.as_ref().ok_or_else(stale)?;
        // After a native timezone notification, the cached system location
        // can be several minutes old. Only the frame can supply this hint.
        if method == "frame" && data.len() < 256
            && let Ok(payload) = serde_json::from_str::<Value>(data)
            && let Some(zone) = payload["zone"].as_str()
        {
            self.zone = TimeZone::get(zone).ok();
        }
        let clock = || self.zone.clone().map_or_else(Zoned::now, |zone| Timestamp::now().to_zoned(zone));
        match method {
            "frame" => return current.frame_at(clock),
            "get" => return Ok(current.snapshot(self.undo.is_some(), &clock())),
            _ => {}
        }
        if data.len() > MAX_IMPORT * 3 {
            return Err(bad("Use a smaller theme"));
        }
        let p: Value = serde_json::from_str(data).map_err(|_| bad("Invalid colors"))?;
        if p["revision"] != current.revision {
            return Err(stale());
        }
        if method == "preview" {
            return current.preview(&p, &clock());
        }
        let mut next = if method == "undo" {
            self.undo.clone().ok_or_else(|| bad("Nothing to undo"))?
        } else {
            let mut next = current.clone();
            next.change(method, &p)?;
            next
        };
        next.revision = id();
        next.validate()?;
        let bytes = serde_json::to_vec(&next)?;
        if bytes.len() > MAX_BYTES {
            return Err(bad("Remove an imported look first"));
        }
        store
            .write_bytes_no_backup(PATH, &bytes)
            .map_err(|_| bad("Couldn’t save this look"))?;
        self.undo = if method == "undo" { None } else { Some(current.clone()) };
        let response = next.snapshot(self.undo.is_some(), &clock());
        self.current = Some(next);
        Ok(response)
    }
}

#[cfg(test)]
mod tests;
