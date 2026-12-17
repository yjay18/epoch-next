/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One visible caption panel per profile. No transcript or file contents are
//! persisted automatically. The native picker owns the only file input.
mod cues;
#[cfg(test)]
mod tests;

use crate::{
    compare::quote,
    notes,
    page_context::{display_text, may_share, restorable},
    storage::Store,
};
use cues::{Cue, File, MAX_SHIFT, MAX_TIME, clock, lines, plain};
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::{BTreeMap, VecDeque};
use std::{io, path::Path};
use uuid::Uuid;

const HISTORY: usize = 120;
const LOCAL: u32 = 12;

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
fn stale() -> io::Error {
    io::Error::other("The media or its subtitles changed. Open captions again.")
}
fn missing() -> io::Error {
    io::Error::other("Play a video or audio track in this tab first")
}
fn field(p: &Value, k: &str) -> io::Result<u64> {
    p[k].as_u64().ok_or_else(stale)
}

#[derive(Debug, Deserialize, PartialEq, Eq)]
struct Track {
    index: u32,
    label: String,
    language: String,
    captions: bool,
    showing: bool,
}

impl Track {
    fn parse(value: &Value) -> io::Result<Self> {
        let row: Self = serde_json::from_value(value.clone()).map_err(|_| stale())?;
        if row.index >= LOCAL || row.label.len() > 800 || row.language.len() > 256 {
            return Err(stale());
        }
        Ok(row)
    }
    fn name(&self) -> String {
        let label = display_text(&self.label, 52);
        let lang = display_text(&self.language, 20);
        let label = if label.is_empty() {
            if self.captions {
                "Captions".into()
            } else {
                "Subtitles".into()
            }
        } else {
            label
        };
        if lang.is_empty() || lang.eq_ignore_ascii_case(&label) {
            label
        } else {
            format!("{label} · {lang}")
        }
    }
    fn matches(&self, other: &Self) -> bool {
        self.index == other.index
            && self.label == other.label
            && self.language == other.language
            && self.captions == other.captions
    }
}

#[derive(Clone, Copy, Debug, Deserialize, PartialEq, Eq)]
struct Media {
    node: i64,
    asset: u32,
    video: bool,
}

struct Choice {
    media: Media,
    track: Option<Track>,
    key: String,
    title: String,
    playing: bool,
}

fn choices(report: &Value) -> io::Result<Vec<Choice>> {
    let media = report["media"]
        .as_array()
        .filter(|rows| rows.len() <= 8)
        .ok_or_else(missing)?;
    let mut result = Vec::new();
    for (i, row) in media.iter().enumerate() {
        let player: Media = serde_json::from_value(row.clone()).map_err(|_| stale())?;
        let playing = row["playing"].as_bool().ok_or_else(stale)?;
        let tracks = row["tracks"]
            .as_array()
            .filter(|items| items.len() <= LOCAL as usize)
            .ok_or_else(stale)?;
        let prefix = if media.len() > 1 {
            format!("{} {} · ", if player.video { "Video" } else { "Audio" }, i + 1)
        } else {
            String::new()
        };
        for item in tracks {
            let track = Track::parse(item)?;
            result.push(Choice {
                media: player,
                key: id(),
                title: format!("{prefix}{}", track.name()),
                track: Some(track),
                playing,
            });
        }
        result.push(Choice {
            media: player,
            key: id(),
            title: format!("{prefix}Open subtitle file…"),
            track: None,
            playing,
        });
    }
    // Prefer already showing subtitles. Keep the document's order on ties.
    result.sort_by_key(|row| {
        (
            !row.playing,
            row.track.is_none(),
            row.track.as_ref().is_none_or(|t| !t.showing),
        )
    });
    if result.is_empty() {
        return Err(missing());
    }
    Ok(result)
}

struct Session {
    owner: String,
    view: u64,
    url: String,
    host: String,
    namespace: u64,
    doc: u64,
    choices: Vec<Choice>,
    selected: usize,
    file: Option<File>,
    shift: i64,
    revision: u64,
    seen: VecDeque<(i64, String)>,
    changed: u64,
}

fn source(p: &Value) -> io::Result<(u64, &str)> {
    let data = &p["source"];
    if data["private"] != false || data["capture"] != false {
        return Err(stale());
    }
    let url = data["url"].as_str().ok_or_else(stale)?;
    let title = data["title"].as_str().filter(|t| t.len() <= 2400).ok_or_else(stale)?;
    may_share(url, title).map_err(|_| io::Error::other("Choose a regular media page without sensitive information"))?;
    Ok((field(data, "view")?, url))
}

impl Session {
    fn new(p: &Value) -> io::Result<Self> {
        let (view, url) = source(p)?;
        let report = &p["report"];
        let host = restorable(url)
            .and_then(|u| u.host_str().map(str::to_owned))
            .ok_or_else(stale)?;
        Ok(Self {
            owner: id(),
            view,
            url: url.into(),
            host,
            namespace: field(report, "namespace")?,
            doc: field(report, "doc")?,
            choices: choices(report)?,
            selected: 0,
            file: None,
            shift: 0,
            revision: 1,
            seen: VecDeque::new(),
            changed: 0,
        })
    }

    fn target(&self) -> Value {
        let selected = &self.choices[self.selected];
        let index = selected.track.as_ref().map_or(LOCAL, |t| t.index);
        json!({"namespace":self.namespace,"doc":self.doc,"node":selected.media.node,
            "asset":selected.media.asset,"index":index,"shift":self.shift})
    }

    fn state(&self) -> Value {
        let selected = &self.choices[self.selected];
        let enabled = selected.track.is_some() || self.file.is_some();
        let request = self.target();
        let choices: Vec<_> = self
            .choices
            .iter()
            .map(|row| {
                let title = if self.file.is_some() && row.key == selected.key {
                    "Local file · Change…".to_owned()
                } else {
                    row.title.clone()
                };
                json!({"title":title,"key":row.key,"file":row.track.is_none()})
            })
            .collect();
        let offset = if self.shift == 0 {
            "In sync".into()
        } else {
            format!("{:+.2} s", self.shift as f64 / 1000.)
        };
        json!({"ok":true,"owner":self.owner,"host":self.host,"selected":selected.key,"choices":choices,
            "offset":offset,"revision":self.revision,"enabled":enabled,"file":self.file.is_some(),
            "request":if enabled{format!("captions:{request}")}else{String::new()}})
    }

    fn select(&mut self, p: &Value) -> io::Result<Value> {
        let index = self
            .choices
            .iter()
            .position(|choice| p["key"] == choice.key)
            .ok_or_else(stale)?;
        let file = if self.choices[index].track.is_none() {
            Some(File::read(Path::new(p["path"].as_str().ok_or_else(stale)?))?)
        } else {
            None
        };
        self.file = file;
        self.selected = index;
        self.seen.clear();
        self.changed += 1;
        self.shift = 0;
        self.revision += 1;
        Ok(self.state())
    }

    fn adjust(&mut self, p: &Value) -> io::Result<Value> {
        let step = p["step"]
            .as_i64()
            .filter(|n| matches!(n, -250 | 0 | 250))
            .ok_or_else(stale)?;
        self.shift = if step == 0 {
            0
        } else {
            (self.shift + step).clamp(-MAX_SHIFT, MAX_SHIFT)
        };
        self.revision += 1;
        Ok(self.state())
    }

    fn live(&self, row: &Value, at: i64) -> io::Result<(Vec<Cue>, Option<i64>)> {
        if let Some(file) = &self.file {
            return Ok(file.at(at));
        }
        let expected = self.choices[self.selected].track.as_ref().ok_or_else(stale)?;
        if !expected.matches(&Track::parse(&row["track"])?) {
            return Err(stale());
        }
        let input = row["lines"].as_array().filter(|v| v.len() <= 4).ok_or_else(stale)?;
        let mut cues = Vec::new();
        for entry in input.iter().rev() {
            let start = entry["start"]
                .as_i64()
                .filter(|t| (0..=MAX_TIME).contains(t))
                .ok_or_else(stale)?;
            let end = if entry["end"].is_null() {
                MAX_TIME
            } else {
                entry["end"]
                    .as_i64()
                    .filter(|t| *t >= start && *t <= MAX_TIME)
                    .ok_or_else(stale)?
            };
            // start, end and position are rounded to the same millisecond.
            if start > at || end < at {
                return Err(stale());
            }
            let text = plain(entry["text"].as_str().filter(|t| t.len() <= 8192).ok_or_else(stale)?);
            if !text.is_empty() {
                cues.push(Cue { start, end, text });
            }
        }
        let next = row["next"].as_i64().filter(|t| *t >= at && *t <= MAX_TIME);
        Ok((cues, next))
    }

    fn remember(&mut self, cues: &[Cue]) {
        let mut grouped: BTreeMap<i64, Vec<Cue>> = BTreeMap::new();
        for cue in cues {
            grouped.entry(cue.start).or_default().push(cue.clone());
        }
        for (start, group) in grouped {
            let text = lines(&group);
            if let Some(stored) = self.seen.iter_mut().rev().find(|row| row.0 == start) {
                if stored.1 == text {
                    continue;
                }
                stored.1 = text;
            } else {
                self.seen.push_back((start, text));
                if self.seen.len() > HISTORY {
                    self.seen.pop_front();
                }
            }
            self.changed += 1;
        }
    }

    fn tick(&mut self, p: &Value) -> io::Result<Value> {
        let report = &p["report"];
        if field(report, "namespace")? != self.namespace || field(report, "doc")? != self.doc {
            return Err(stale());
        }
        let row = &report["source"];
        let media: Media = serde_json::from_value(row.clone()).map_err(|_| stale())?;
        if self.choices[self.selected].media != media {
            return Err(stale());
        }
        let ms = row["position"]
            .as_i64()
            .filter(|t| (0..=MAX_TIME).contains(t))
            .ok_or_else(stale)?;
        let rate = row["rate"]
            .as_f64()
            .filter(|v| (0.0..=32.).contains(v))
            .ok_or_else(stale)?;
        let playing = row["playing"].as_bool().ok_or_else(stale)?;
        let at = ms - self.shift;
        let (cues, next) = self.live(row, at)?;
        self.remember(&cues);
        let delay = if !playing || rate == 0. {
            700
        } else if let Some(next) = next {
            (((next - at) as f64 / rate).ceil() as i64).clamp(35, 420)
        } else {
            420
        };
        Ok(
            json!({"ok":true,"delay":delay,"playing":playing,"position":clock(ms),"line":lines(&cues),
            "seen":self.seen.len(),"changed":self.changed}),
        )
    }

    fn history(&self, p: &Value) -> Value {
        let needle = display_text(p["query"].as_str().unwrap_or_default(), 160).to_lowercase();
        let rows: Vec<_> = self
            .seen
            .iter()
            .rev()
            .filter(|(_, text)| needle.is_empty() || text.to_lowercase().contains(&needle))
            .map(|(at, text)| json!({"time":clock(*at+self.shift),"line":text,"at":at}))
            .collect();
        json!({"ok":true,"rows":rows,"changed":self.changed})
    }

    fn seek(&self, p: &Value) -> io::Result<Value> {
        let at = p["at"].as_i64().ok_or_else(stale)?;
        if !self.seen.iter().any(|(start, _)| *start == at) {
            return Err(stale());
        }
        let mut target = self.target();
        target["seek"] = json!((at + self.shift).clamp(0, MAX_TIME));
        Ok(json!({"ok":true,"request":format!("captions:{target}")}))
    }

    fn note(&self, store: &Store, p: &Value) -> io::Result<Value> {
        if self.seen.is_empty() || field(p, "changed")? != self.changed {
            return Err(io::Error::other("The captions changed. Review the latest lines first."));
        }
        let mut markdown = format!("Captions from {}\n\n", quote(&self.host));
        for (at, text) in &self.seen {
            markdown.push_str(&format!("> **{}**  {}\n\n", clock(*at + self.shift), quote(text)));
        }
        let note = notes::call(
            store,
            "create",
            &json!({"title":format!("Captions — {}",self.host),"markdown":markdown}),
        )?;
        Ok(json!({"ok":true,"id":note["doc"]["id"]}))
    }
}

#[derive(Default)]
pub(crate) struct Captions(Option<Session>);

impl Captions {
    fn call(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        if method == "open" {
            let session = Session::new(p)?;
            let state = session.state();
            self.0 = Some(session);
            return Ok(state);
        }
        let session = self.0.as_mut().filter(|s| p["owner"] == s.owner).ok_or_else(stale)?;
        if method == "close" {
            self.0 = None;
            return Ok(json!({"ok":true}));
        }
        let (view, url) = source(p)?;
        if session.view != view || session.url != url || field(p, "revision")? != session.revision {
            return Err(stale());
        }
        match method {
            "select" => session.select(p),
            "adjust" => session.adjust(p),
            "tick" => session.tick(p),
            "history" => Ok(session.history(p)),
            "seek" => session.seek(p),
            "note" => session.note(store, p),
            _ => Err(stale()),
        }
    }

    pub(crate) fn handle(&mut self, store: &Store, method: &str, data: &str) -> String {
        let payload = (data.len() <= 256 * 1024)
            .then(|| serde_json::from_str::<Value>(data).ok())
            .flatten();
        payload
            .as_ref()
            .ok_or_else(stale)
            .and_then(|p| self.call(store, method, p))
            .unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
            .to_string()
    }
}
