/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Profile look, document-local playback choices and frame state. Neither an
//! address nor a music sample ever belongs in the profile's visualizer file.

mod dynamics;
mod launch;
mod lyrics;

use crate::{audio::FRAME, page_context, storage::Store};
use dynamics::Dynamics;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashMap;
use std::io;
use std::time::{Duration, Instant};
use uuid::Uuid;

const FILE: &str = "visualizer.json";
const DESIGNS: [(&str, &str); 10] = [
    ("orbit", "Orbit"),
    ("constellation", "Constellation"),
    ("glyph-rain", "Glyph rain"),
    ("ink", "Ink"),
    ("kaleidoscope", "Kaleidoscope"),
    ("liquid-metal", "Liquid metal"),
    ("paradox", "Paradox"),
    ("topography", "Topography"),
    ("tunnel", "Tunnel"),
    ("vinyl", "Vinyl"),
];
const PALETTES: [&str; 5] = ["epoch", "mono", "ember", "ice", "neon"];

fn bad() -> io::Error {
    io::Error::other("Couldn’t open the visualizer")
}
fn stale() -> io::Error {
    io::Error::other("Choose a playing tab again")
}

#[derive(Clone, Serialize, Deserialize, PartialEq, Debug)]
#[serde(deny_unknown_fields)]
struct Look {
    design: String,
    palette: String,
    intensity: u16,
    calm: bool,
}

impl Default for Look {
    fn default() -> Self {
        Self {
            design: "orbit".into(),
            palette: "epoch".into(),
            intensity: 100,
            calm: false,
        }
    }
}

impl Look {
    fn normalize(mut self) -> Self {
        if self.palette == "dot" {
            self.palette = "epoch".into();
        }
        self
    }
    fn valid(&self) -> bool {
        DESIGNS.iter().any(|(id, _)| *id == self.design)
            && PALETTES.contains(&self.palette.as_str())
            && (30..=170).contains(&self.intensity)
    }
    fn read(store: &Store) -> io::Result<Self> {
        let path = store.resolve(FILE)?;
        if path.try_exists()? && path.metadata()?.len() > 4096 {
            return Err(bad());
        }
        Ok(store
            .read_json_with(FILE, |v| {
                serde_json::from_value::<Self>(v)
                    .ok()
                    .map(Self::normalize)
                    .filter(Self::valid)
            })?
            .unwrap_or_default())
    }
    fn update(&self, p: &Value, store: &Store) -> io::Result<Self> {
        let next = serde_json::from_value::<Self>(p["look"].clone())
            .ok()
            .map(Self::normalize)
            .filter(Self::valid)
            .ok_or_else(|| io::Error::other("Choose a design, palette and intensity"))?;
        if &next != self {
            store.write_bytes_no_backup(FILE, &serde_json::to_vec(&next)?)?;
        }
        Ok(next)
    }
}

struct Tab {
    id: String,
    title: String,
    host: String,
    url: String,
    view: u64,
}

impl Tab {
    fn candidate(row: &Value) -> Option<Self> {
        let address = row["url"].as_str()?;
        let title = row["title"].as_str()?;
        if title.len() > 2400 {
            return None;
        }
        page_context::may_share(address, title).ok()?;
        let host = page_context::restorable(address)?.host_str()?.to_owned();
        let title = if title.contains("://") || page_context::sensitive_detail(title) {
            String::new()
        } else {
            page_context::display_text(title, 160)
        };
        Some(Self {
            id: Uuid::new_v4().simple().to_string(),
            title: if title.is_empty() { host.clone() } else { title },
            host,
            url: address.into(),
            view: row["view"].as_u64()?,
        })
    }
    fn label(&self) -> Value {
        json!({"title":self.title,"host":self.host,"id":self.id})
    }
}

#[derive(Default)]
enum Input {
    #[default]
    Idle,
    Preview,
    Playback,
}

#[derive(Default)]
struct Session {
    choices: Vec<Tab>,
    offered: Option<Instant>,
    input: Input,
    dynamics: Dynamics,
    started: Option<Instant>,
    visible_time: f32,
    last_poll: Option<Instant>,
    lyrics: Option<lyrics::Lyrics>,
    source: Option<(u64, String)>,
}

impl Session {
    fn list(&mut self, p: &Value) -> io::Result<Value> {
        let tabs = p["tabs"].as_array().ok_or_else(bad)?;
        self.choices = tabs.iter().take(64).filter_map(Tab::candidate).collect();
        self.offered = Some(Instant::now());
        let items: Vec<_> = self.choices.iter().map(Tab::label).collect();
        Ok(json!({"ok":true,"items":items}))
    }
    fn activate(&mut self, p: &Value) -> io::Result<Value> {
        if self.offered.is_none_or(|t| t.elapsed() >= Duration::from_secs(60)) {
            return Err(stale());
        }
        let tab = self.choices.iter().find(|t| p["id"] == t.id).ok_or_else(stale)?;
        // Native adapter consumes the view and URL, then drops them from the reply.
        let result = json!({"ok":true,"tab":tab.label(),"native":{"view":tab.view,"url":tab.url}});
        *self = Self {
            input: Input::Playback,
            source: Some((tab.view, tab.url.clone())),
            ..Default::default()
        };
        Ok(result)
    }
    fn suspend(&mut self) {
        self.started = None;
        self.last_poll = None;
        self.dynamics = Default::default();
        if let Some(lyrics) = &mut self.lyrics {
            let _ = lyrics.at(None);
        }
    }
    fn lyrics(&mut self, p: &Value) -> io::Result<Value> {
        if !matches!(self.input, Input::Playback) {
            return Err(stale());
        }
        if let Some(step) = p["adjust"].as_i64() {
            return self.lyrics.as_mut().ok_or_else(stale)?.adjust(step);
        }
        let text = p["text"].as_str().ok_or_else(bad)?;
        if text.is_empty() {
            self.lyrics = None;
            return Ok(json!({"ok":true,"count":0,"shift":0}));
        }
        let lyrics = lyrics::Lyrics::parse(text)?;
        let result = lyrics.info();
        self.lyrics = Some(lyrics);
        Ok(result)
    }
    fn sample(&mut self, p: &Value, calm: bool) -> io::Result<Value> {
        let now = Instant::now();
        if self
            .last_poll
            .is_some_and(|last| now.duration_since(last) < Duration::from_millis(12))
        {
            return Ok(json!({"ok":true,"skip":true}));
        }
        let time = self
            .started
            .map(|last| now.duration_since(last).as_secs_f32())
            .unwrap_or_default();
        let elapsed = self.visible_time + time.min(0.18);
        let packet = match self.input {
            Input::Idle => return Err(stale()),
            Input::Preview => dynamics::preview(elapsed),
            Input::Playback => {
                let bytes = p["levels"].as_array().filter(|v| v.len() == FRAME).ok_or_else(stale)?;
                let mut packet = [0u8; FRAME];
                for (target, v) in packet.iter_mut().zip(bytes) {
                    *target = v.as_u64().and_then(|b| b.try_into().ok()).ok_or_else(stale)?;
                }
                packet
            }
        };
        if time > 0.5 {
            self.dynamics = Default::default();
        }
        self.last_poll = Some(now);
        self.started = Some(now);
        self.visible_time = elapsed;
        let audio = self.dynamics.frame(&packet, elapsed, calm);
        let mut frame = json!({"ok":true,"time":elapsed,"audio":audio});
        if let Some(lyrics) = &mut self.lyrics {
            let position = p["position"].as_i64().filter(|ms| (0..=86_400_000).contains(ms));
            frame["timed"] = Value::Bool(position.is_some());
            if let Some(cue) = lyrics.at(position) {
                frame["cue"] = cue;
            }
        }
        Ok(frame)
    }
}

#[derive(Default)]
pub(crate) struct Visualizers {
    look: Option<Look>,
    views: HashMap<u64, Session>,
    launches: HashMap<u64, launch::Launch>,
}

impl Visualizers {
    pub(crate) fn call(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        if matches!(method, "command" | "stage" | "discard" | "claim") {
            return self.launch(method, p);
        }
        let owner = p["owner"].as_u64().ok_or_else(bad)?;
        if method == "close" {
            self.views.remove(&owner);
            return Ok(json!({"ok":true}));
        }
        if self.look.is_none() {
            self.look = Some(Look::read(store)?);
        }
        let look = self.look.as_mut().unwrap();
        if method == "open" {
            if self.views.len() >= 8 && !self.views.contains_key(&owner) {
                return Err(io::Error::other("Close another visualizer first"));
            }
            self.views.entry(owner).or_default();
            return Ok(json!({"ok":true,"look":look,"designs":DESIGNS,"palettes":PALETTES,
                "still":Dynamics::default().frame(&[0;FRAME],0.,true)}));
        }
        let view = self.views.get_mut(&owner).ok_or_else(stale)?;
        match method {
            "look" => {
                *look = look.update(p, store)?;
                Ok(json!({"ok":true,"look":look}))
            }
            "list" => view.list(p),
            "attach" => view.activate(p),
            "lyrics" => view.lyrics(p),
            "preview" => {
                *view = Session {
                    input: Input::Preview,
                    ..Default::default()
                };
                Ok(json!({"ok":true}))
            }
            "stop" => {
                *view = Session::default();
                Ok(json!({"ok":true}))
            }
            "suspend" => {
                view.suspend();
                Ok(json!({"ok":true}))
            }
            "sample" => view.sample(p, look.calm || p["reduce"] == true),
            _ => Err(bad()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    struct Profile(Store);
    impl Profile {
        fn new() -> Self {
            Self(Store::new(
                std::env::temp_dir().join(format!("epoch-viz-{}", Uuid::new_v4())),
            ))
        }
    }
    impl Drop for Profile {
        fn drop(&mut self) {
            let _ = std::fs::remove_dir_all(self.0.root());
        }
    }
    #[test]
    fn only_a_fresh_choice_in_its_own_document_can_receive_levels() {
        let temp = Profile::new();
        let store = &temp.0;
        let mut v = Visualizers::default();
        for owner in [1, 2] {
            v.call(store, "open", &json!({"owner":owner})).unwrap();
        }
        let choices = v
            .call(
                store,
                "list",
                &json!({"owner":1,"tabs":[
                    {"url":"https://radio.example/listen?q=hidden","title":"  All   jazz  ","view":43},
                    {"url":"https://login:password@radio.example/","title":"Test","view":41},
                    {"url":"https://mail.example/auth/login","title":"Login","view":44},
                    {"url":"file:///private/recording.wav","title":"Local","view":45}
                ]}),
            )
            .unwrap();
        assert_eq!(choices["items"].as_array().unwrap().len(), 1);
        assert_eq!(choices["items"][0]["title"], "All jazz");
        assert!(!choices.to_string().contains("hidden"));
        assert!(!choices.to_string().contains("view"));
        let id = &choices["items"][0]["id"];
        for owner in [0, 2] {
            assert!(v.call(store, "attach", &json!({"owner":owner,"id":id})).is_err());
        }
        let p = json!({"owner":1,"id":id,"view":99,"url":"https://fake.example/"});
        let selected = v.call(store, "attach", &p).unwrap();
        assert_eq!(selected["native"]["view"], 43);
        assert!(v.call(store, "attach", &p).is_err());
        assert!(v.call(store, "sample", &p).is_err());
        for packet in [vec![0; FRAME - 1], vec![260; FRAME], vec![0; FRAME + 1]] {
            assert!(v.call(store, "sample", &json!({"owner":1,"levels":packet})).is_err());
        }
        let levels = json!({"owner":1,"levels":vec![200;FRAME]});
        assert_eq!(v.call(store, "sample", &levels).unwrap()["audio"]["playing"], true);
        v.call(store, "suspend", &p).unwrap();
        assert_eq!(v.call(store, "sample", &levels).unwrap()["audio"]["beat"], false);
        v.call(store, "stop", &p).unwrap();
        assert!(v.call(store, "sample", &levels).is_err());
        v.call(store, "preview", &p).unwrap();
        assert_eq!(v.call(store, "sample", &p).unwrap()["audio"]["playing"], true);
        v.call(store, "close", &p).unwrap();
        assert!(v.call(store, "sample", &p).is_err());
        assert!(!store.root().join(FILE).exists());
    }
    #[test]
    fn only_the_approved_design_settings_survive_a_restart() {
        let temp = Profile::new();
        let store = &temp.0;
        let mut v = Visualizers::default();
        let p = json!({"owner":3});
        let opened = v.call(store, "open", &p).unwrap();
        assert_eq!(opened["designs"].as_array().unwrap().len(), 10);
        let look = json!({"design":"paradox","palette":"ice","intensity":160,"calm":true});
        v.call(store, "look", &json!({"owner":3,"look":look})).unwrap();
        for (k, val) in [
            ("design", json!("../../another")),
            ("palette", json!("blue")),
            ("intensity", json!(171)),
            ("url", json!("private")),
        ] {
            let mut changed = look.clone();
            changed[k] = val;
            assert!(v.call(store, "look", &json!({"owner":3,"look":changed})).is_err());
        }
        v.call(store, "preview", &p).unwrap();
        let mut fresh = Visualizers::default();
        assert_eq!(fresh.call(store, "open", &p).unwrap()["look"], look);
        assert!(fresh.call(store, "sample", &p).is_err());
        let disk = std::fs::read(store.root().join(FILE)).unwrap();
        assert_eq!(serde_json::from_slice::<Value>(&disk).unwrap(), look);

        store
            .write_bytes_no_backup(FILE, br#"{"design":"orbit","palette":"dot","intensity":100,"calm":false}"#)
            .unwrap();
        let mut legacy = Visualizers::default();
        assert_eq!(legacy.call(store, "open", &p).unwrap()["look"]["palette"], "epoch");
    }
}
