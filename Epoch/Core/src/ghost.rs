/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Native task controller. The Qt desk presents a review and executes a
//! single typed instruction at a time. No page, prompt or provider can obtain
//! an operation or complete it. Pausing discards outstanding approvals.

#[cfg(any(target_os = "macos", target_os = "linux"))]
mod agent;
mod report;
#[cfg(test)]
mod tests;

use crate::{chat::Chat, page_context, research, storage::Store};
use report::{Snapshot, Source};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet, VecDeque};
use std::io;
use std::time::{Duration, Instant};
use uuid::Uuid;

const MAX_TASKS: usize = 4;
const MAX_PAGES: usize = 8;
const MAX_STEPS: usize = 24;
const CHECK_IN: usize = 4;
const LIFETIME: Duration = Duration::from_secs(15 * 60);
const APPROVAL: Duration = Duration::from_secs(120);
const TIMEOUT: Duration = Duration::from_secs(22);

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}

fn bad(message: &str) -> io::Error {
    io::Error::other(message.to_string())
}

fn stale() -> io::Error {
    bad("That step is no longer available. Review the current page again.")
}

fn clean(raw: &str, max: usize) -> String {
    raw.chars()
        .filter(|c| !c.is_control() && !matches!(*c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        .take(max)
        .collect::<String>()
        .trim()
        .to_string()
}

pub(crate) fn is_public_address(raw: &str, testing: bool) -> bool {
    if raw.is_empty() || raw.len() > 2048 || clean(raw, 2048) != raw || raw.contains('\\') {
        return false;
    }
    let Some(url) = page_context::restorable(raw) else {
        return false;
    };
    if testing && raw.starts_with("http://127.0.0.1:") && url.host_str() == Some("127.0.0.1") && url.port().is_some() {
        return true;
    }
    if url.scheme() != "https" || url.port().is_some() {
        return false;
    }
    let Some(domain) = url.domain().map(|d| d.trim_end_matches('.')) else {
        return false;
    };
    if !domain.contains('.')
        || ["localhost", "internal", "local", "lan", "home.arpa", "onion"]
            .iter()
            .any(|tail| domain == *tail || domain.strip_suffix(tail).is_some_and(|s| s.ends_with('.')))
    {
        return false;
    }
    page_context::classify(raw, "") != page_context::SharePolicy::Refused
}

pub(crate) fn address(raw: &str, testing: bool) -> io::Result<String> {
    let invalid = || bad("Choose a public HTTPS page without sign-in, payment or account details");
    if raw.is_empty() || raw.len() > 2048 || clean(raw, 2048) != raw || raw.contains('\\') {
        return Err(invalid());
    }
    let url = page_context::restorable(raw).ok_or_else(invalid)?;
    // Only the native offscreen test in a disposable profile can set this flag.
    let fixture = testing
        && raw.starts_with("http://127.0.0.1:")
        && url.host_str() == Some("127.0.0.1")
        && url.port().is_some()
        && page_context::may_share(raw, "").is_ok();
    if !fixture && research::fetchable(raw).is_none() {
        return Err(invalid());
    }
    Ok(url.into())
}

#[derive(Default)]
pub(crate) struct Tasks {
    runs: HashMap<String, Task>,
    #[cfg(any(target_os = "macos", target_os = "linux"))]
    bridge: agent::Bridge,
}

enum Step {
    Visit(String),
    Read(String),
    Control {
        url: String,
        detail: String,
        command: String,
    },
}

impl Step {
    fn describe(&self) -> String {
        match self {
            Self::Visit(url) => format!("Open {url}"),
            Self::Read(_) => "Read the visible main text and look for matches".to_owned(),
            Self::Control { detail, .. } => detail.clone(),
        }
    }

    fn destination(&self) -> &str {
        match self {
            Self::Visit(url) | Self::Read(url) | Self::Control { url, .. } => url,
        }
    }
}

enum State {
    Review {
        token: String,
        issued: Instant,
    },
    Running {
        ticket: String,
        issued: Instant,
        step: Step,
    },
    Paused,
    Owner,
    Ready,
}

struct Task {
    testing: bool,
    updated: Instant,
    id: String,
    goal: String,
    state: State,
    view: Option<u64>,
    next: VecDeque<Step>,
    page: Option<Snapshot>,
    sources: Vec<Source>,
    completed: Vec<String>,
    issued: usize,
    since_review: usize,
    notice: String,
}

impl Task {
    fn new(p: &Value, now: Instant) -> io::Result<Self> {
        let testing = p["testLoopback"] == true;
        let goal = p["goal"].as_str().unwrap_or("").trim();
        if clean(goal, 320) != goal {
            return Err(bad("Use a single line of up to 320 characters"));
        }
        let targets = p["urls"]
            .as_array()
            .filter(|v| (1..=MAX_PAGES).contains(&v.len()))
            .ok_or_else(|| bad("Choose one to eight pages"))?;
        let mut next = VecDeque::new();
        let mut seen = HashSet::new();
        for row in targets {
            let url = address(row.as_str().ok_or_else(stale)?.trim(), testing)?;
            if seen.insert(url.clone()) {
                next.push_back(Step::Visit(url.clone()));
                next.push_back(Step::Read(url));
            }
        }
        let mut task = Self {
            testing,
            id: id(),
            updated: now,
            goal: goal.to_owned(),
            next,
            view: None,
            state: State::Paused,
            issued: 0,
            since_review: 0,
            completed: vec![],
            page: None,
            sources: vec![],
            notice: String::new(),
        };
        task.review(now, "Review each destination before starting");
        Ok(task)
    }

    fn review(&mut self, now: Instant, message: &str) {
        self.state = State::Review {
            token: id(),
            issued: now,
        };
        self.notice = message.to_owned();
    }

    fn interrupt(&mut self, take_over: bool, message: &str) {
        self.state = if take_over { State::Owner } else { State::Paused };
        self.page = None;
        self.next.clear();
        self.notice = message.to_owned();
    }

    fn advance(&mut self, now: Instant) {
        if self.next.is_empty() {
            self.state = State::Ready;
            self.notice = "Steps complete".to_owned();
        } else if self.issued >= MAX_STEPS {
            self.interrupt(false, "Step limit reached. Start another task to continue.");
        } else if self.since_review >= CHECK_IN {
            self.review(now, "Four steps complete. Review the next steps.");
        } else if let Some(step) = self.next.pop_front() {
            self.page = None;
            self.issued += 1;
            self.since_review += 1;
            self.notice = step.describe();
            self.state = State::Running {
                ticket: id(),
                issued: now,
                step,
            };
        }
    }

    fn complete(&mut self, p: &Value, now: Instant) -> io::Result<()> {
        let State::Running { ticket, issued, step } = &self.state else {
            return Err(stale());
        };
        if p["ticket"] != *ticket {
            return Err(stale());
        }
        if now.saturating_duration_since(*issued) >= TIMEOUT || p["failed"] == true {
            self.interrupt(false, "This step did not finish. Check the page or take over.");
            return Ok(());
        }
        if p["url"] != step.destination() || p["loading"] != false {
            self.interrupt(false, "The page changed. Review it before reading anything else.");
            return Ok(());
        }
        let title = p["title"].as_str().unwrap_or_default();
        if page_context::may_share(step.destination(), title).is_err() {
            self.interrupt(false, "This page needs your attention. Task actions are paused.");
            return Ok(());
        }
        let label = step.describe();
        match step {
            Step::Visit(_) => {}
            Step::Control { .. } => {
                if p["result"]["applied"] != true {
                    self.interrupt(false, "That control changed. Review the page again.");
                    return Ok(());
                }
            }
            Step::Read(url) => match Snapshot::read(url, title, p["result"].clone(), &self.goal, self.testing) {
                Ok((page, source)) => {
                    self.page = Some(page);
                    self.sources.retain(|s| s.url != source.url);
                    if self.sources.len() == MAX_PAGES {
                        self.sources.remove(0);
                    }
                    self.sources.push(source);
                }
                Err(error) => {
                    self.interrupt(false, &error.to_string());
                    return Ok(());
                }
            },
        }
        self.completed.push(label);
        self.advance(now);
        Ok(())
    }

    fn handle(&mut self, method: &str, p: &Value, now: Instant) -> io::Result<()> {
        if self.view.is_some_and(|view| p["view"] != view) {
            return Err(stale());
        }
        match method {
            "approve" => {
                let State::Review { token, issued } = &self.state else {
                    return Err(stale());
                };
                if p["approval"] != *token || now.saturating_duration_since(*issued) >= APPROVAL {
                    return Err(stale());
                }
                let view = p["view"].as_u64().filter(|v| *v != 0).ok_or_else(stale)?;
                if let Some(step) = self.next.front()
                    && !matches!(step, Step::Visit(_))
                    && (p["url"] != step.destination() || p["loading"] != false)
                {
                    return Err(stale());
                }
                self.view = Some(view);
                self.since_review = 0;
                self.advance(now);
            }
            "action" if matches!(self.state, State::Ready) => {
                let queue = self.page.as_ref().ok_or_else(stale)?.stage(p)?;
                if self.issued + queue.len() > MAX_STEPS {
                    return Err(bad("Start another task to continue"));
                }
                self.next = queue;
                self.review(now, "Check the action and its destination");
            }
            "cancel" if matches!(self.state, State::Review { .. }) && self.page.is_some() => {
                self.next.clear();
                self.state = State::Ready;
                self.notice = "Action cancelled".into();
            }
            "complete" => self.complete(p, now)?,
            "pause" if self.view.is_some() => self.interrupt(false, "Paused. The site can still update."),
            "take" if self.view.is_some() => self.interrupt(true, "You have control. Automatic steps are paused."),
            "return" if self.view.is_some() && !matches!(self.state, State::Running { .. }) => {
                if p["loading"] != false || self.issued >= MAX_STEPS {
                    return Err(bad("Wait for the page to finish or start a new task"));
                }
                let url = address(p["url"].as_str().ok_or_else(stale)?, self.testing)?;
                page_context::may_share(&url, p["title"].as_str().unwrap_or(""))?;
                self.page = None;
                self.next = VecDeque::from([Step::Read(url)]);
                self.review(now, "Read the current page again. Earlier steps stay cancelled.");
            }
            _ => return Err(stale()),
        }
        self.updated = now;
        Ok(())
    }

    fn output(&self) -> Value {
        let mut output = json!({"ok":true,"id":self.id,"goal":self.goal,"message":self.notice,
            "count":self.issued,"limit":MAX_STEPS,"completed":self.completed,"sources":self.sources});
        output["phase"] = json!(match &self.state {
            State::Running { ticket, step, .. } => {
                let mut instruction = json!({"ticket":ticket,"url":step.destination()});
                match step {
                    Step::Visit(_) => instruction["kind"] = json!("visit"),
                    Step::Read(_) => {
                        instruction["kind"] = json!("read");
                        instruction["command"] = json!("ghost:inspect");
                    }
                    Step::Control { command, .. } => {
                        instruction["kind"] = json!("control");
                        instruction["command"] = json!(command);
                    }
                }
                output["step"] = instruction;
                "running"
            }
            State::Review { token, .. } => {
                output["approval"] = json!(token);
                output["review"] = json!(self.next.iter().take(CHECK_IN).map(Step::describe).collect::<Vec<_>>());
                output["later"] = json!(self.next.len().saturating_sub(CHECK_IN));
                output["cancel"] = json!(self.page.is_some());
                if let Some(first) = self.next.front() {
                    output["url"] = json!(first.destination());
                }
                "review"
            }
            State::Owner => "owner",
            State::Paused => "paused",
            State::Ready => {
                if let Some(page) = &self.page {
                    output["choices"] = json!(page.choices);
                    output["url"] = json!(page.url);
                }
                "ready"
            }
        });
        output
    }
}

impl Tasks {
    pub fn answer(&mut self, store: Option<&Store>, chat: &mut Chat, method: &str, data: &str) -> Value {
        let now = Instant::now();
        let request = (data.len() <= 2 * 1024 * 1024 + 65536)
            .then(|| serde_json::from_str(data).ok())
            .flatten();
        request
            .ok_or_else(stale)
            .and_then(|p| self.run(store, chat, method, p, now))
            .unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
    }

    fn run(
        &mut self,
        store: Option<&Store>,
        chat: &mut Chat,
        method: &str,
        p: Value,
        now: Instant,
    ) -> io::Result<Value> {
        self.runs
            .retain(|_, t| now.saturating_duration_since(t.updated) < LIFETIME);
        if p["private"] != false {
            return Err(stale());
        }
        #[cfg(any(target_os = "macos", target_os = "linux"))]
        if let Some(operation) = method.strip_prefix("outside:") {
            let enabled = store.is_some_and(|s| chat.enabled(s));
            return self.bridge.call(&mut self.runs, operation, &p, enabled, now);
        }
        if method == "draft" {
            let input = p["input"].as_str().ok_or_else(stale)?;
            let draft = crate::bar::ghost_input(input).unwrap_or("");
            let (head, rest) = draft.split_once(char::is_whitespace).unwrap_or((draft, ""));
            let (url, goal) = if head.contains("://") {
                (address(head, p["testLoopback"] == true)?, rest.trim())
            } else {
                (String::new(), draft)
            };
            if clean(goal, 320) != goal {
                return Err(bad("Use a single line of up to 320 characters"));
            }
            return Ok(json!({"ok":true,"url":url,"goal":goal}));
        }
        if method == "suggest" {
            return Ok(
                json!({"ok":true,"url":address(p["url"].as_str().ok_or_else(stale)?, p["testLoopback"] == true)?}),
            );
        }
        if method == "prepare" {
            if self.runs.len() >= MAX_TASKS {
                return Err(bad("Close another task to start a new one"));
            }
            let task = Task::new(&p, now)?;
            let out = task.output();
            self.runs.insert(task.id.clone(), task);
            return Ok(out);
        }
        let key = p["id"].as_str().ok_or_else(stale)?;
        if method == "close" {
            self.runs.remove(key);
            return Ok(json!({"ok":true}));
        }
        let task = self.runs.get_mut(key).ok_or_else(stale)?;
        if matches!(method, "note" | "chat") {
            if !matches!(task.state, State::Ready | State::Paused)
                || task.view.is_none()
                || p["view"].as_u64() != task.view
            {
                return Err(stale());
            }
            return report::export(&task.sources, &task.goal, store.ok_or_else(stale)?, chat, method);
        }
        task.handle(method, &p, now)?;
        Ok(task.output())
    }
}
