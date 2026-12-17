/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Presentation privacy lives only in this browser instance. Unknown pages stay
//! covered. A reveal checks the original view, process, URL and fresh document
//! report. A tab change, pause or competing reveal revokes the outstanding check.

use crate::page_context;
use serde::Deserialize;
use serde_json::{Value, json};
use std::collections::HashMap;
use std::time::{Duration, Instant};
use uuid::Uuid;

const TTL: Duration = Duration::from_secs(5);
const MAX_HELD: usize = 20;
const MAX_NOTICE_TEXT: u64 = 8192;

#[derive(Default)]
pub(crate) struct Sessions {
    windows: HashMap<String, Option<Check>>,
    held: Vec<u64>,
}

#[derive(Deserialize)]
struct Source {
    view: u64,
    pid: i64,
    url: String,
    title: String,
    private: bool,
    capture: bool,
    loading: bool,
    sensitive: bool,
}

impl Source {
    fn site(&self) -> Option<String> {
        if self.private || self.capture || self.loading || self.sensitive || self.pid <= 0 {
            return None;
        }
        page_context::may_share(&self.url, &self.title).ok()?;
        Some(page_context::restorable(&self.url)?.host_str()?.to_owned())
    }
}

struct Check {
    view: u64,
    pid: i64,
    url: String,
    issued: Instant,
    ticket: String,
}

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}

impl Sessions {
    pub(crate) fn handle(&mut self, method: &str, data: &str) -> Option<String> {
        if data.len() > 16 * 1024 {
            return None;
        }
        let query = serde_json::from_str(data).ok()?;
        Some(self.run(method, &query, Instant::now())?.to_string())
    }

    fn run(&mut self, method: &str, query: &Value, now: Instant) -> Option<Value> {
        if method == "begin" {
            if self.windows.len() >= 64 || query["private"] != false {
                return None;
            }
            let session = id();
            self.windows.insert(session.clone(), None);
            return Some(json!({"session":session}));
        }
        if method == "notify" || method == "withdraw" {
            return self.notification(method, query);
        }
        let session = query["session"].as_str()?;
        let pending = self.windows.get_mut(session)?;
        match method {
            "end" => {
                self.windows.remove(session);
                let release = if self.windows.is_empty() {
                    std::mem::take(&mut self.held)
                } else {
                    Vec::new()
                };
                Some(json!({"release":release}))
            }
            "pause" => {
                *pending = None;
                Some(json!({"visible":false}))
            }
            "check" => {
                *pending = None;
                let source: Source = serde_json::from_value(query.clone()).ok()?;
                source.site()?;
                let ticket = id();
                *pending = Some(Check {
                    view: source.view,
                    pid: source.pid,
                    url: source.url,
                    issued: now,
                    ticket: ticket.clone(),
                });
                Some(json!({"ticket":ticket}))
            }
            "show" => {
                if query["ticket"].as_str()? != pending.as_ref()?.ticket {
                    return None;
                }
                let check = pending.take()?;
                let current: Source = serde_json::from_value(query.clone()).ok()?;
                if now.saturating_duration_since(check.issued) >= TTL
                    || current.view != check.view
                    || current.url != check.url
                    || current.pid != check.pid
                    || query["document"]["url"] != check.url
                    || query["document"]["sensitive"] != false
                {
                    return None;
                }
                let site = current.site()?;
                Some(json!({"visible":true,"site":site}))
            }
            _ => None,
        }
    }

    // Only IDs, replacement relationships and text lengths enter Rust. The
    // platform notification stays in its native object, never in the browser DOM.
    fn notification(&mut self, method: &str, data: &Value) -> Option<Value> {
        let id = data["id"].as_u64()?;
        if method == "withdraw" {
            let removed = self.remove(id);
            return Some(json!({"removed":removed}));
        }
        if self.windows.is_empty() {
            return Some(json!({"hold":false}));
        }
        let replaced = data["replaces"].as_u64().filter(|old| self.remove(*old));
        let reject = self.held.len() >= MAX_HELD || data["text"].as_u64()? > MAX_NOTICE_TEXT || self.held.contains(&id);
        if !reject {
            self.held.push(id);
        }
        Some(json!({"hold":true,"reject":reject,"replaced":replaced}))
    }

    fn remove(&mut self, id: u64) -> bool {
        let before = self.held.len();
        self.held.retain(|n| *n != id);
        before != self.held.len()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn start(sessions: &mut Sessions, now: Instant) -> Value {
        let session = sessions.run("begin", &json!({"private":false}), now).unwrap();
        let url = "https://docs.example.test/meeting?topic=launch";
        json!({"session":session["session"],"url":url,"title":"Planning","view":19,"pid":123,
        "private":false,"capture":false,"sensitive":false,"loading":false,
        "document":{"url":url,"sensitive":false}})
    }

    fn request(sessions: &mut Sessions, q: &Value, now: Instant) -> Value {
        let mut v = q.clone();
        v["ticket"] = sessions.run("check", q, now).unwrap()["ticket"].clone();
        v
    }

    #[test]
    fn only_a_fresh_check_on_the_same_regular_document_can_reveal() {
        let mut sessions = Sessions::default();
        let now = Instant::now();
        assert!(sessions.run("begin", &json!({"private":true}), now).is_none());
        let q = start(&mut sessions, now);
        for (field, wrong) in [
            ("view", json!(21)),
            ("pid", json!(999)),
            ("url", json!("https://example.test/x")),
            ("title", json!("Sign in")),
            ("private", json!(true)),
            ("sensitive", json!(true)),
            ("capture", json!(true)),
            ("loading", json!(true)),
            ("document", json!({"url":q["url"],"sensitive":true})),
            (
                "document",
                json!({"url":"https://example.test/other","sensitive":false}),
            ),
            ("document", json!({"url":q["url"]})),
        ] {
            let input = request(&mut sessions, &q, now);
            let mut changed = input.clone();
            changed[field] = wrong;
            assert!(sessions.run("show", &changed, now).is_none(), "{field}");
            assert!(sessions.run("show", &input, now).is_none());
        }
        let expired = request(&mut sessions, &q, now);
        assert!(sessions.run("show", &expired, now + TTL).is_none());
        let paused = request(&mut sessions, &q, now);
        sessions.run("pause", &q, now).unwrap();
        assert!(sessions.run("show", &paused, now).is_none());
        let older = request(&mut sessions, &q, now);
        let fresh = request(&mut sessions, &q, now);
        assert!(sessions.run("show", &older, now).is_none());
        assert_eq!(
            sessions.run("show", &fresh, now).unwrap(),
            json!({"site":"docs.example.test","visible":true})
        );
        assert!(sessions.run("show", &fresh, now).is_none());
        let gone = request(&mut sessions, &q, now);
        sessions.run("end", &q, now).unwrap();
        assert!(sessions.run("show", &gone, now).is_none());
    }

    #[test]
    fn notifications_wait_for_all_windows_and_respect_replacement_and_close() {
        let mut sessions = Sessions::default();
        let now = Instant::now();
        let a = start(&mut sessions, now);
        let b = start(&mut sessions, now);
        for id in 0..MAX_HELD {
            let v = sessions.run("notify", &json!({"id":id,"text":14}), now).unwrap();
            assert!(v["hold"] == true && v["reject"] == false);
        }
        assert_eq!(
            sessions.run("notify", &json!({"id":85,"text":3}), now).unwrap()["reject"],
            true
        );
        assert_eq!(
            sessions.run("withdraw", &json!({"id":0}), now).unwrap()["removed"],
            true
        );
        assert_eq!(
            sessions.run("withdraw", &json!({"id":0}), now).unwrap()["removed"],
            false
        );
        assert_eq!(
            sessions.run("notify", &json!({"id":86,"text":8193}), now).unwrap()["reject"],
            true
        );
        let replacement = sessions
            .run("notify", &json!({"id":87,"text":55,"replaces":5}), now)
            .unwrap();
        assert_eq!(replacement["replaced"], 5);
        assert_eq!(sessions.run("end", &a, now).unwrap()["release"], json!([]));
        let release = sessions.run("end", &b, now).unwrap();
        let ids = release["release"].as_array().unwrap();
        assert!(!ids.contains(&json!(5)) && !ids.contains(&json!(0)));
        assert_eq!(ids.len(), MAX_HELD - 1);
        assert_eq!(ids.last().unwrap(), 87);
        assert_eq!(
            sessions.run("notify", &json!({"id":88,"text":14}), now).unwrap()["hold"],
            false
        );
    }
}
