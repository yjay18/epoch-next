/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Native video picker. A menu belongs to one top-level document. Its options
//! never carry a media URL, a selector, or a page-controlled command string.

use crate::page_context;
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet};
use std::time::{Duration, Instant};
use uuid::Uuid;

const TTL: Duration = Duration::from_secs(30);
const MAX_VIDEOS: usize = 24;

#[derive(Default)]
pub(crate) struct Menus(HashMap<u64, Menu>);

#[derive(Deserialize, PartialEq)]
struct Source {
    view: u64,
    url: String,
    namespace: u64,
    doc: u64,
    private: bool,
    capture: bool,
}

#[derive(Deserialize)]
struct Report {
    url: String,
    namespace: u64,
    doc: u64,
    rows: Vec<Video>,
}

#[derive(Deserialize)]
struct Video {
    id: u64,
    asset: u32,
    active: bool,
    playing: bool,
    width: u32,
    height: u32,
    area: u32,
    seconds: u32,
    position: Option<[u8; 2]>,
}

struct Menu {
    source: Source,
    opened: Instant,
    options: Vec<(String, Video)>,
}

impl Video {
    fn label(&self, index: usize, multiple: bool) -> String {
        let location = match self.position.filter(|_| multiple) {
            Some([0..=35, 0..=35]) => " · Top left",
            Some([65..=100, 0..=35]) => " · Top right",
            Some([0..=35, 65..=100]) => " · Bottom left",
            Some([65..=100, 65..=100]) => " · Bottom right",
            Some([0..=35, _]) => " · Left",
            Some([65..=100, _]) => " · Right",
            Some([_, 0..=35]) => " · Top",
            Some([_, 65..=100]) => " · Bottom",
            _ => "",
        };
        let state = match (self.active, self.playing) {
            (true, _) => "Return to tab",
            (_, true) => "Playing",
            _ => "Paused",
        };
        let duration = match self.seconds {
            0 => String::new(),
            s if s < 3600 => format!("   ·   {}:{:02}", s / 60, s % 60),
            s => format!("   ·   {}:{:02}:{:02}", s / 3600, s / 60 % 60, s % 60),
        };
        format!(
            "Video {index}{location}   ·   {state}   ·   {} × {}{duration}",
            self.width, self.height
        )
    }
}

impl Menus {
    pub(crate) fn handle(&mut self, method: &str, data: &str) -> Option<String> {
        if data.len() > 48 * 1024 {
            return None;
        }
        let query = serde_json::from_str(data).ok()?;
        Some(self.run(method, query, Instant::now())?.to_string())
    }

    fn run(&mut self, method: &str, mut query: Value, now: Instant) -> Option<Value> {
        self.0
            .retain(|_, menu| now.saturating_duration_since(menu.opened) < TTL);
        let source: Source = serde_json::from_value(query["source"].take()).ok()?;
        if source.private || source.capture || source.namespace == 0 || source.doc == 0 {
            self.0.remove(&source.view);
            return None;
        }
        page_context::restorable(&source.url)?;
        match method {
            "list" => {
                self.0.remove(&source.view);
                let report: Report = serde_json::from_value(query["document"].take()).ok()?;
                if report.url != source.url
                    || report.doc != source.doc
                    || report.namespace != source.namespace
                    || report.rows.len() > MAX_VIDEOS
                    || self.0.len() >= 16
                {
                    return None;
                }
                let mut ids = HashSet::new();
                let multiple = report.rows.len() > 1;
                let mut options = Vec::new();
                for (i, video) in report.rows.into_iter().enumerate() {
                    if !ids.insert(video.id) || video.id == 0 {
                        return None;
                    }
                    if !video.active && (video.area == 0 || video.width == 0 || video.height == 0) {
                        continue;
                    }
                    let token = Uuid::new_v4().simple().to_string();
                    let label = video.label(i + 1, multiple);
                    options.push((token, video, label));
                }
                options.sort_by_key(|(_, v, _)| std::cmp::Reverse((v.active, v.playing, v.area)));
                let menu = options
                    .iter()
                    .map(|(token, _, label)| json!({"token":token,"label":label}))
                    .collect();
                if !options.is_empty() {
                    let options = options.into_iter().map(|(token, video, _)| (token, video)).collect();
                    self.0.insert(
                        source.view,
                        Menu {
                            source,
                            opened: now,
                            options,
                        },
                    );
                }
                Some(Value::Array(menu))
            }
            "choose" => {
                let menu = self.0.remove(&source.view)?;
                if source != menu.source {
                    return None;
                }
                let token = query["token"].as_str()?;
                let (_, video) = menu.options.into_iter().find(|(t, _)| t == token)?;
                Some(json!({
                    "url":source.url, "namespace":source.namespace, "doc":source.doc,
                    "id":video.id, "asset":video.asset, "active":video.active,
                }))
            }
            _ => None,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn source() -> Value {
        json!({"view":5, "namespace":2, "doc":9007199254740997u64, "url":"https://example.org/watch", "private":false,"capture":false})
    }

    fn list() -> Value {
        let mut document = source();
        document["rows"] = json!([
            {"id":8,"asset":15,"active":false,"playing":false,"width":1920,"height":1080,"area":20000,"seconds":83},
            {"id":9,"asset":23,"active":false,"playing":true,"width":320,"height":180,"area":6000,"seconds":3691},
            {"id":10,"asset":6,"active":true,"playing":false,"width":160,"height":90,"area":0,"seconds":0}
        ]);
        json!({"source":source(),"document":document})
    }

    #[test]
    fn native_video_options_are_ranked_opaque_and_spent_together() {
        let mut menus = Menus::default();
        let now = Instant::now();
        let rows = menus.run("list", list(), now).unwrap();
        assert_eq!(rows[0]["label"], "Video 3   ·   Return to tab   ·   160 × 90");
        assert_eq!(rows[1]["label"], "Video 2   ·   Playing   ·   320 × 180   ·   1:01:31");
        assert!(!rows.to_string().contains("example.org"));
        assert!(!rows.to_string().contains("asset"));
        let select = |i: usize| json!({"source":source(),"token":rows[i]["token"],"id":123,"active":true});
        let choice = menus.run("choose", select(1), now).unwrap();
        assert_eq!(choice["id"], 9);
        assert_eq!(choice["active"], false);
        assert_eq!(choice["asset"], 23);
        assert!(menus.run("choose", select(0), now).is_none());
    }

    #[test]
    fn changed_expired_replaced_or_private_video_menus_fail_closed() {
        let mut menus = Menus::default();
        let now = Instant::now();
        for change in [
            json!({"view":8}),
            json!({"doc":3}),
            json!({"namespace":1}),
            json!({"url":"https://example.org/watch#other"}),
            json!({"private":true}),
            json!({"capture":true}),
        ] {
            let options = menus.run("list", list(), now).unwrap();
            let mut current = source();
            current
                .as_object_mut()
                .unwrap()
                .extend(change.as_object().unwrap().clone());
            assert!(
                menus
                    .run("choose", json!({"source":current,"token":options[0]["token"]}), now)
                    .is_none()
            );
        }
        let mut bad = list();
        bad["document"]["rows"][1]["id"] = json!(8);
        assert!(menus.run("list", bad, now).is_none());
        let mut private = list();
        private["source"]["private"] = json!(true);
        assert!(menus.run("list", private, now).is_none());
        let mut nav = list();
        nav["document"]["doc"] = json!(1);
        assert!(menus.run("list", nav, now).is_none());
        for replace in [true, false] {
            let rows = menus.run("list", list(), now).unwrap();
            if replace {
                menus.run("list", list(), now).unwrap();
            }
            let at = if replace { now } else { now + TTL };
            assert!(
                menus
                    .run("choose", json!({"source":source(),"token":rows[1]["token"]}), at)
                    .is_none()
            );
        }
    }
}
