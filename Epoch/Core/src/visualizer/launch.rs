/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Window changes are native-only. Route a source once, by the destination
//! view ID, without putting a title, an address or a transfer token in history.
use super::{DESIGNS, Input, Session, Tab, Visualizers, bad, lyrics, stale};
use crate::bar;
use serde_json::{Value, json};
use std::io;
use std::time::{Duration, Instant};

const TTL: Duration = Duration::from_secs(15);

pub(super) struct Launch {
    ticket: String,
    tab: Option<Tab>,
    mini: bool,
    design: Option<String>,
    lyrics: Option<lyrics::Lyrics>,
    created: Instant,
}

fn design_id(name: &str) -> io::Result<&'static str> {
    DESIGNS
        .iter()
        .find(|(id, _)| *id == name)
        .map(|d| d.0)
        .ok_or_else(|| io::Error::other("Unknown design. Try /viz tunnel or /viz pip vinyl."))
}

fn command(input: &str) -> io::Result<Value> {
    let args = bar::visualizer_input(input)
        .filter(|s| s.len() <= 100)
        .ok_or_else(bad)?;
    let args = args.to_ascii_lowercase();
    let mut parts = args.split_whitespace().peekable();
    let mini = matches!(parts.peek(), Some(&"pip" | &"mini"));
    if mini {
        parts.next();
    }
    if matches!(parts.peek(), Some(&"mic" | &"microphone")) {
        return Err(io::Error::other(
            "This visualizer uses tab audio. Start playback in this tab first.",
        ));
    }
    let name = parts.collect::<Vec<_>>().join("-");
    let design = (!name.is_empty()).then(|| design_id(&name)).transpose()?;
    Ok(json!({"ok":true, "mini":mini, "design":design}))
}

impl Visualizers {
    pub(super) fn launch(&mut self, method: &str, p: &Value) -> io::Result<Value> {
        self.launches.retain(|_, launch| launch.created.elapsed() < TTL);
        if method == "discard" {
            let receiver = p["receiver"].as_u64().ok_or_else(bad)?;
            if self
                .launches
                .get(&receiver)
                .is_some_and(|pending| p["ticket"] == pending.ticket)
            {
                self.launches.remove(&receiver);
            }
            return Ok(json!({"ok":true}));
        }
        if p["private"] != false {
            return Err(stale());
        }
        if method == "command" {
            return command(p["input"].as_str().ok_or_else(bad)?);
        }
        let receiver = p["receiver"].as_u64().ok_or_else(bad)?;
        if method == "stage" {
            if self.launches.len() >= 8 || self.launches.contains_key(&receiver) {
                return Err(io::Error::other("Wait for the visualizer to finish opening"));
            }
            let mini = p["mini"].as_bool().ok_or_else(bad)?;
            let design = match &p["design"] {
                Value::Null => None,
                v => Some(design_id(v.as_str().ok_or_else(bad)?)?.to_owned()),
            };
            let tab = match &p["source"] {
                Value::Null if !mini && p["from"].is_null() => None,
                row => Some(
                    Tab::candidate(row)
                        .filter(|tab| tab.view != receiver)
                        .ok_or_else(stale)?,
                ),
            };
            let lyrics = if !p["from"].is_null() {
                let owner = p["from"].as_u64().ok_or_else(stale)?;
                let prior = self.views.get_mut(&owner).ok_or_else(stale)?;
                let next = tab.as_ref().ok_or_else(stale)?;
                if !prior
                    .source
                    .as_ref()
                    .is_some_and(|(id, url)| *id == next.view && url == &next.url)
                {
                    return Err(stale());
                }
                prior.suspend();
                std::mem::take(prior).lyrics
            } else {
                None
            };
            let ticket = uuid::Uuid::new_v4().simple().to_string();
            self.launches.insert(
                receiver,
                Launch {
                    ticket: ticket.clone(),
                    tab,
                    mini,
                    design,
                    lyrics,
                    created: Instant::now(),
                },
            );
            return Ok(json!({"ok":true,"ticket":ticket}));
        }
        let owner = p["owner"].as_u64().ok_or_else(stale)?;
        let view = self.views.get_mut(&owner).ok_or_else(stale)?;
        let Some(next) = self.launches.remove(&receiver) else {
            return Ok(json!({"ok":true,"claimed":false}));
        };
        let mut look = self.look.clone().ok_or_else(bad)?;
        if let Some(design) = next.design {
            look.design = design;
        }
        let mut result = json!({"ok":true,"claimed":true,"mini":next.mini,"look":look});
        *view = Session::default();
        if let Some(tab) = next.tab {
            result["tab"] = tab.label();
            result["native"] = json!({"view":tab.view,"url":tab.url});
            if let Some(lyrics) = &next.lyrics {
                result["lyrics"] = lyrics.info();
            }
            view.input = Input::Playback;
            view.source = Some((tab.view, tab.url));
            view.lyrics = next.lyrics;
        }
        Ok(result)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::storage::Store;

    fn scratch() -> Store {
        Store::new(std::env::temp_dir().join(format!("epoch-viz-window-{}", uuid::Uuid::new_v4())))
    }

    #[test]
    fn only_a_local_command_can_request_a_design_and_pop_out() {
        for text in [
            "/VISUALIZE pip  Liquid metal",
            "/viz Mini liquid-metal",
            "/visualizer pip liQuid-Metal",
        ] {
            assert_eq!(
                command(text).unwrap(),
                json!({"ok":true,"mini":true,"design":"liquid-metal"})
            );
            assert_eq!(bar::resolve(text, &[], false).unwrap().url, "about:visualizer");
            let rows = bar::suggestions(text, false, false, 5).unwrap();
            assert_eq!(rows[0]["draft"], true);
            assert!(!rows.to_string().contains("metal"));
            assert_eq!(bar::suggestions(text, true, false, 5).unwrap(), json!([]));
        }
        assert_eq!(command("/viz").unwrap()["design"], Value::Null);
        for (id, name) in DESIGNS {
            assert_eq!(command(&format!("/viz {name}")).unwrap()["design"], id);
        }
        for text in [
            "/viz/abc",
            "/visualize pip mic",
            "/viz vinyl pip",
            "/viz pip ../bad",
            "/viz mic",
            "https://example.com/",
        ] {
            assert!(command(text).is_err());
        }
        assert_eq!(bar::resolve("/viz mic", &[], true).unwrap().url, "about:visualizer");
    }

    #[test]
    fn launches_are_single_use_regular_only_and_expire_with_the_destination() {
        let mut v = Visualizers::default();
        let store = scratch();
        let mut p = json!({"private":false,"receiver":80,"owner":31,"mini":true,"design":"tunnel",
        "source":{"title":"https://radio.example/user","url":"https://radio.example/station","view":60}});
        v.call(&store, "open", &p).unwrap();
        for (field, invalid) in [
            ("private", json!(true)),
            ("private", Value::Null),
            ("mini", json!("true")),
            ("design", json!("../../vinyl")),
            ("receiver", json!(60)),
            ("source", Value::Null),
        ] {
            let mut other = p.clone();
            other[field] = invalid;
            assert!(v.launch("stage", &other).is_err());
        }
        let invalidated = v.launch("stage", &p).unwrap();
        assert!(v.launch("stage", &p).is_err());
        p["receiver"] = json!(81);
        assert_eq!(v.launch("claim", &p).unwrap()["claimed"], false);
        p["receiver"] = json!(80);
        p["private"] = json!(true);
        assert!(v.launch("claim", &p).is_err());
        p["private"] = json!(false);
        v.launches.get_mut(&80).unwrap().created -= TTL;
        assert_eq!(v.launch("claim", &p).unwrap()["claimed"], false);
        v.launch("stage", &p).unwrap();
        v.launch("discard", &json!({"receiver":80,"ticket":invalidated["ticket"]}))
            .unwrap();
        let result = v.launch("claim", &p).unwrap();
        assert_eq!(result["tab"]["title"], "radio.example");
        assert_eq!(result["look"]["design"], "tunnel");
        assert_eq!(v.launch("claim", &p).unwrap()["claimed"], false);
        assert_eq!(v.call(&store, "open", &p).unwrap()["look"]["design"], "orbit");
        assert!(!store.root().exists());
    }

    #[test]
    fn a_change_of_window_moves_timed_cues_only_for_the_identical_source() {
        let mut v = Visualizers::default();
        let store = scratch();
        let mut p = json!({"private":false,"receiver":80,"owner":31,"mini":false,"design":"tunnel",
            "source":{"title":"Harbour","url":"https://radio.example/station","view":60}});
        v.call(&store, "open", &p).unwrap();
        v.launch("stage", &p).unwrap();
        v.launch("claim", &p).unwrap();
        v.call(
            &store,
            "lyrics",
            &json!({"owner":31,"text":"[00:01.00]First line\n[00:08.00]Second line"}),
        )
        .unwrap();
        v.call(&store, "lyrics", &json!({"owner":31,"adjust":250})).unwrap();
        let before = v
            .call(
                &store,
                "sample",
                &json!({"owner":31,"levels":vec![150;72],"position":3333}),
            )
            .unwrap();
        assert!(before["cue"].to_string().contains("First line"));
        p["from"] = json!(31);
        p["owner"] = json!(32);
        p["receiver"] = json!(81);
        p["mini"] = json!(true);
        v.call(&store, "open", &p).unwrap();
        for (k, value) in [("view", json!(62)), ("url", json!("https://radio.example/other"))] {
            let mut other = p.clone();
            other["source"][k] = value;
            assert!(v.launch("stage", &other).is_err());
        }
        v.launch("stage", &p).unwrap();
        assert!(
            v.call(&store, "sample", &json!({"owner":31,"levels":vec![150;72]}))
                .is_err()
        );
        let next = v.launch("claim", &p).unwrap();
        assert_eq!(next["lyrics"]["shift"], 250);
        assert!(!next.to_string().contains("First line"));
        let after = v
            .call(
                &store,
                "sample",
                &json!({"owner":32,"levels":vec![150;72],"position":3333}),
            )
            .unwrap();
        assert_eq!(before["cue"], after["cue"]);
        assert!(!store.root().exists());
    }
}
