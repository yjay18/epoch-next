/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Native playback controls. A media action carries the identity being
//! displayed, not "whichever tab last made sound". The Hub reads the current
//! session again immediately before dispatch. Nothing is stored in a profile.

use serde::Deserialize;
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::cmp::Reverse;
use url::Url;

const DAY: u64 = 86_400_000;
const SKIP: u64 = 10_000;

#[derive(Clone, Deserialize)]
struct Source {
    view: u64,
    source: u64,
    activation: u64,
    private: bool,
    capture: bool,
    address: String,
    title: String,
    artist: String,
    playing: bool,
    duration: Option<u64>,
    position: Option<u64>,
    actions: Vec<String>,
}

fn text(input: &str, max: usize) -> String {
    input
        .split_whitespace()
        .flat_map(|word| word.chars().chain(std::iter::once(' ')))
        .filter(|&ch| {
            !ch.is_control()
                && !matches!(ch, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}'..='\u{200f}')
        })
        .take(max)
        .collect::<String>()
        .trim()
        .to_owned()
}

fn clock(ms: u64) -> String {
    let (minutes, seconds) = (ms / 60_000, ms / 1_000 % 60);
    if minutes < 60 {
        format!("{minutes}:{seconds:02}")
    } else {
        format!("{}:{:02}:{seconds:02}", minutes / 60, minutes % 60)
    }
}

impl Source {
    fn host(&self) -> Option<String> {
        if self.private || self.capture || self.address.len() > 8192 || self.actions.len() > 32 {
            return None;
        }
        let url = Url::parse(&self.address).ok()?;
        if !matches!(url.scheme(), "http" | "https") || !url.username().is_empty() || url.password().is_some() {
            return None;
        }
        Some(url.host_str()?.to_owned())
    }

    fn key(&self) -> String {
        // Counters can repeat across renderers or after a navigation. Bind the
        // source, track metadata and playback state. Advancing time is harmless.
        let bytes = serde_json::to_vec(&(
            self.view,
            self.source,
            self.activation,
            &self.address,
            &self.title,
            &self.artist,
            self.playing,
            self.duration,
        ))
        .unwrap_or_default();
        format!("{:x}", Sha256::digest(bytes))
    }

    fn timeline(&self) -> Option<(u64, u64)> {
        let duration = self.duration.filter(|d| (1..=DAY).contains(d))?;
        let position = self.position.filter(|p| *p <= duration)?;
        Some((position, duration))
    }

    fn can(&self, action: &str) -> bool {
        self.actions.iter().any(|a| a == action)
    }

    fn describe(&self) -> Option<Value> {
        let host = self.host()?;
        let mut title = text(&self.title, 150);
        if title.is_empty() {
            title.clone_from(&host);
        }
        let toggle = if self.playing { "pause" } else { "play" };
        let mut result = json!({
            "view":self.view, "key":self.key(), "host":host, "title":title, "artist":text(&self.artist,90),
            "playing":self.playing, "toggle":self.can(toggle).then_some(toggle),
            "previous":self.can("previous"), "next":self.can("next"),
        });
        if let Some((position, duration)) = self.timeline() {
            result["time"] = json!({
                "position":position, "duration":duration, "now":clock(position),
                "end":clock(duration), "seek":self.can("seek"),
                "forward":position < duration && (self.can("forward") || self.can("seek")),
                "back":position > 0 && (self.can("back") || self.can("seek"))
            });
        }
        Some(result)
    }

    fn action(&self, request: &Value) -> Option<Value> {
        self.host()?;
        if request["key"] != self.key() || request["view"] != self.view {
            return None;
        }
        let name = request["action"].as_str()?;
        let play = if self.playing { "pause" } else { "play" };
        if (name == play || matches!(name, "previous" | "next")) && self.can(name) {
            return Some(json!({"action":name}));
        }
        let (position, duration) = self.timeline()?;
        let target = match name {
            "seek" => request["position"].as_u64().filter(|p| *p <= duration)?,
            "back" => position.saturating_sub(SKIP),
            "forward" => (position + SKIP).min(duration),
            _ => return None,
        };
        if self.can("seek") {
            Some(json!({"action":"seek","position":target}))
        } else if name != "seek" && self.can(name) && target != position {
            Some(json!({"action":name,"offset":target.abs_diff(position)}))
        } else {
            None
        }
    }
}

#[derive(Deserialize)]
struct Choice {
    view: u64,
    playing: bool,
    recent: u64,
}

// Keep the user's choice across pauses and newly active background tabs.
// If it disappears, make the user pick another source rather than silently
// moving the transport controls under the pointer to a different one.
fn order(data: &Value) -> Option<Value> {
    let rows: Vec<Choice> = serde_json::from_value(data.get("rows")?.clone()).ok()?;
    if rows.len() > 512 || data["private"] != false {
        return None;
    }
    let chosen = data["chosen"].as_u64();
    let mut sorted: Vec<_> = (0..rows.len()).collect();
    sorted.sort_by_key(|&i| (!rows[i].playing, Reverse(rows[i].recent)));
    let selected = match chosen {
        Some(view) => sorted.iter().copied().find(|&i| rows[i].view == view),
        None => sorted.first().copied(),
    };
    let active = selected.is_some_and(|i| rows[i].playing);
    Some(
        json!({"order":sorted, "selected":selected, "lost": chosen.is_some() && selected.is_none(),
                "refresh": if active { 850 } else { 2200 }}),
    )
}

pub(crate) fn handle(method: &str, data: &str) -> Option<String> {
    if data.len() > 128 * 1024 {
        return None;
    }
    let result = match method {
        "describe" => serde_json::from_str::<Source>(data).ok()?.describe(),
        "action" => {
            let mut fields: Value = serde_json::from_str(data).ok()?;
            let current: Source = serde_json::from_value(fields["current"].take()).ok()?;
            current.action(&fields)
        }
        "order" => order(&serde_json::from_str(data).ok()?),
        _ => None,
    };
    Some(result.unwrap_or(Value::Null).to_string())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn track() -> Source {
        Source {
            view: 808,
            source: 200,
            activation: 3,
            private: false,
            capture: false,
            address: "https://music.example.test/track?id=private-token#lyrics".into(),
            title: "São\nJorge \u{202e}Sunrise".into(),
            artist: "  The   Dawn\tChorus  ".into(),
            playing: true,
            duration: Some(3_710_200),
            position: Some(2260),
            actions: ["play", "pause", "seek", "next", "forward"].map(str::to_owned).to_vec(),
        }
    }
    fn request(t: &Source, name: &str) -> Value {
        json!({"view":t.view,"key":t.key(),"action":name})
    }

    #[test]
    fn leaked_metadata_and_ineligible_sessions_are_excluded() {
        let mut t = track();
        let card = t.describe().unwrap();
        assert_eq!(card["title"], "São Jorge Sunrise");
        assert_eq!(card["artist"], "The Dawn Chorus");
        assert_eq!(card["host"], "music.example.test");
        assert_eq!(card["time"]["now"], "0:02");
        assert_eq!(card["time"]["end"], "1:01:50");
        assert!(!card.to_string().contains("private-token"));
        let command = request(&t, "next");
        t.capture = true;
        assert!(t.describe().is_none() && t.action(&command).is_none());
        t.capture = false;
        t.private = true;
        assert!(t.describe().is_none() && t.action(&command).is_none());
        t.private = false;
        for address in [
            "file:///song",
            "https://name:password@music.example.test/",
            "about:blank",
        ] {
            t.address = address.into();
            assert!(t.describe().is_none() && t.action(&request(&t, "next")).is_none());
        }
    }

    #[test]
    fn never_redirect_a_control_to_a_different_tab_track_page_or_state() {
        let source = track();
        let action = request(&source, "pause");
        let supported = source.action(&action).unwrap();
        assert_eq!(supported["action"], "pause");
        for update in [
            Source {
                view: 809,
                ..source.clone()
            },
            Source {
                source: 201,
                ..source.clone()
            },
            Source {
                activation: 4,
                ..source.clone()
            },
            Source {
                address: "https://music.example.test/track?b".into(),
                ..source.clone()
            },
            Source {
                title: "new song".into(),
                ..source.clone()
            },
            Source {
                playing: false,
                ..source.clone()
            },
            Source {
                actions: vec!["play".into()],
                ..source.clone()
            },
        ] {
            assert!(update.action(&action).is_none());
        }
        for unknown in ["play", "previous", "stop", "call", "togglecamera"] {
            assert!(source.action(&request(&source, unknown)).is_none());
        }
    }

    #[test]
    fn seeking_requires_a_valid_timeline_and_current_capabilities() {
        let mut t = track();
        let back = request(&t, "back");
        t.position = Some(4800);
        assert_eq!(t.action(&back).unwrap()["position"], 0);
        let mut direct = request(&t, "seek");
        direct["position"] = json!(59000);
        assert_eq!(t.action(&direct).unwrap()["position"], 59000);
        direct["position"] = json!(DAY);
        assert!(t.action(&direct).is_none());
        t.position = Some(t.duration.unwrap() - 700);
        let forward = request(&t, "forward");
        assert_eq!(t.action(&forward).unwrap()["position"], t.duration.unwrap());
        t.actions.retain(|a| a != "seek");
        assert_eq!(t.action(&forward).unwrap()["offset"], 700);
        assert!(t.action(&back).is_none());
        t.position = Some(DAY + 1);
        assert!(t.action(&forward).is_none());
        assert!(t.describe().unwrap()["time"].is_null());
        t.duration = None;
        assert!(t.action(&request(&t, "seek")).is_none());
        assert!(t.action(&request(&t, "pause")).is_some());
    }

    #[test]
    fn keep_the_selected_view_even_if_other_tracks_start_playing() {
        let mut p = json!({"private":false,"rows":[
            {"view":10,"playing":false,"recent":100},
            {"view":11,"playing":true,"recent":3},
            {"view":12,"playing":true,"recent":7}
        ]});
        let start = order(&p).unwrap();
        assert_eq!(start["order"], json!([2, 1, 0]));
        assert_eq!(start["selected"], 2);
        p["chosen"] = json!(10);
        assert_eq!(order(&p).unwrap()["selected"], 0);
        p["chosen"] = json!(9);
        let gone = order(&p).unwrap();
        assert!(gone["selected"].is_null());
        assert_eq!(gone["lost"], true);
        p["private"] = json!(true);
        assert!(order(&p).is_none());
    }
}
