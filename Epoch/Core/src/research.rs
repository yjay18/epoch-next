/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! User-reviewed research. Web addresses and the contents of documents come
//! from different trust domains. Nothing a document says is an instruction.

use crate::page_context;
use serde_json::{Value, json};
use url::Url;

pub(crate) fn fetchable(input: &str) -> Option<Url> {
    if input.len() > 2048 || input.chars().any(|c| c.is_whitespace() || c.is_control()) {
        return None;
    }
    page_context::may_share(input, "").ok()?;
    let mut url = page_context::restorable(input)?;
    if url.scheme() != "https" || url.port().is_some() {
        return None;
    }
    let domain = url.domain()?.trim_end_matches('.');
    if !domain.contains('.')
        || ["localhost", "internal", "local", "lan", "home.arpa", "onion"]
            .iter()
            .any(|tail| domain == *tail || domain.strip_suffix(tail).is_some_and(|s| s.ends_with('.')))
    {
        return None;
    }
    // A GET is not always read-only. Exclude routes commonly used for account
    // actions. Even an ordinary-looking destination requires explicit review.
    let path = url::form_urlencoded::parse(url.as_str().as_bytes())
        .flat_map(|(k, v)| [k, v])
        .collect::<Vec<_>>()
        .join(" ")
        .to_ascii_lowercase();
    if path.split(|c: char| !c.is_ascii_alphanumeric()).any(|word| {
        matches!(
            word,
            "confirm"
                | "logout"
                | "signout"
                | "unsubscribe"
                | "activate"
                | "verify"
                | "approve"
                | "delete"
                | "remove"
                | "token"
                | "invite"
                | "reset"
                | "purchase"
                | "transfer"
                | "redeem"
                | "webhook"
        )
    }) {
        return None;
    }
    url.set_fragment(None);
    (url.as_str().len() <= 2048).then_some(url)
}

pub(crate) fn check_address(data: &str) -> Option<String> {
    let v: Value = (data.len() <= 8192)
        .then(|| serde_json::from_str(data).ok())
        .flatten()?;
    let url = fetchable(v.get("url")?.as_str()?)?;
    Some(json!({"url":url.as_str()}).to_string())
}

#[cfg(test)]
mod address_tests {
    use super::*;
    #[test]
    fn restricts_new_requests_to_reviewable_web_addresses() {
        for s in [
            "https://user:pass@news.test/a",
            "https://127.0.0.1/a",
            "https://localhost/",
            "https://[::1]/",
            "https://site.local/",
            "http://news.test",
            "https://pay.test/",
            "https://news.test:4443/",
            "https://example.test/confirm",
            "https://news.test/DELETE",
            "https://news.test/%6cogout",
            "https://news.test/a?token=private",
            "https://news.test/a#access_token=secret",
            "https://news.test/go?redirect=signout",
            "javascript:alert(1)",
            "file:///tmp/one",
            "https://news.test/cat\nfoo",
        ] {
            assert!(fetchable(s).is_none(), "{s}");
        }
        assert_eq!(
            fetchable("https://news.test/doc?a=1#heading").unwrap().as_str(),
            "https://news.test/doc?a=1"
        );
    }
}

mod routines;
mod sources;

use crate::{
    chat::Chat,
    compare::{passages, quote},
    notes,
    storage::Store,
};
use sources::{Evidence, Target};
use std::collections::{HashSet, VecDeque};
use std::io;
use std::time::{Duration, Instant};
use uuid::Uuid;

const TTL: Duration = Duration::from_secs(15 * 60);
const LIMIT: usize = 8;
const REQUEST_LIMIT: usize = 12;
const CHECKPOINT: usize = 4;
const MAX_TABS: usize = 256;

fn id() -> String {
    Uuid::new_v4().simple().to_string()
}
fn bad(message: &str) -> io::Error {
    io::Error::other(message)
}
fn stale() -> io::Error {
    bad("This plan changed or expired. Start a fresh review.")
}

fn task(value: &Value) -> io::Result<String> {
    let v = value.as_str().unwrap_or("").trim();
    if v.is_empty() || v.chars().count() > 320 || v.chars().any(char::is_control) || passages::terms(v).is_empty() {
        return Err(bad("Describe what to look for in 320 characters or less"));
    }
    Ok(v.to_owned())
}
pub(crate) fn terms(text: &str) -> Vec<String> {
    passages::terms(text)
        .into_iter()
        .filter(|w| {
            !matches!(
                w.as_str(),
                "a" | "an"
                    | "the"
                    | "in"
                    | "on"
                    | "me"
                    | "about"
                    | "using"
                    | "and"
                    | "or"
                    | "to"
                    | "of"
                    | "is"
                    | "are"
                    | "with"
                    | "for"
                    | "from"
                    | "please"
                    | "what"
                    | "these"
                    | "this"
                    | "which"
                    | "how"
                    | "my"
                    | "i"
                    | "research"
                    | "compare"
                    | "find"
                    | "summarise"
                    | "summarize"
                    | "read"
                    | "check"
                    | "tab"
                    | "tabs"
                    | "pages"
                    | "report"
                    | "brief"
                    | "sources"
            )
        })
        .collect()
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum Phase {
    Ready,
    Review,
    Running,
    Paused,
    Done,
    Stopped,
}
impl Phase {
    fn name(self) -> &'static str {
        match self {
            Self::Ready => "ready",
            Self::Review => "review",
            Self::Running => "running",
            Self::Paused => "paused",
            Self::Done => "done",
            Self::Stopped => "stopped",
        }
    }
}

struct Receipt {
    target: Target,
    error: Option<String>,
}

struct Session {
    owner: u64,
    updated: Instant,
    revision: String,
    phase: Phase,
    goal: String,
    options: Vec<Target>,
    queue: VecDeque<Target>,
    ticket: Option<String>,
    passed: usize,
    attempts: usize,
    interrupted: usize,
    proposals: Vec<Target>,
    evidence: Vec<Evidence>,
    receipt: Vec<Receipt>,
    routine: Option<routines::Routine>,
    report: Option<Value>,
}

impl Session {
    fn new(owner: u64, goal: String) -> Self {
        Self {
            owner,
            updated: Instant::now(),
            revision: id(),
            phase: Phase::Ready,
            goal,
            options: vec![],
            queue: VecDeque::new(),
            ticket: None,
            passed: 0,
            attempts: 0,
            interrupted: 0,
            proposals: vec![],
            evidence: vec![],
            receipt: vec![],
            routine: None,
            report: None,
        }
    }
    fn remaining(&self) -> usize {
        LIMIT
            .saturating_sub(self.receipt.len())
            .min(REQUEST_LIMIT.saturating_sub(self.attempts))
    }
    fn prepare(&mut self, p: &Value) -> io::Result<()> {
        if !matches!(self.phase, Phase::Ready | Phase::Review | Phase::Done | Phase::Stopped) {
            return Err(stale());
        }
        let goal = task(&p["goal"])?;
        if !self.receipt.is_empty() && goal != self.goal {
            return Err(bad("Start fresh to change the research question"));
        }
        let entries = p["entries"].as_array().ok_or_else(stale)?;
        if entries.is_empty() || entries.len() > self.remaining() {
            return Err(bad("Choose at least one source within the remaining step limit"));
        }
        let mut next = VecDeque::new();
        let mut seen = self
            .receipt
            .iter()
            .map(|r| r.target.url.clone())
            .collect::<HashSet<_>>();
        for entry in entries {
            let item = match (entry["key"].as_str(), entry["url"].as_str()) {
                (Some(key), None) => self
                    .options
                    .iter()
                    .chain(self.proposals.iter())
                    .chain(self.queue.iter())
                    .find(|t| t.key == key)
                    .ok_or_else(stale)?
                    .clone(),
                (None, Some(input)) => fetchable(input.trim())
                    .and_then(|u| Target::link(u, ""))
                    .ok_or_else(|| bad("Use a public HTTPS page without private details or account actions"))?,
                _ => return Err(stale()),
            };
            if !seen.insert(item.url.clone()) {
                return Err(bad("That address is already in this research"));
            }
            next.push_back(item);
        }
        self.goal = goal;
        self.routine = None;
        self.report = None;
        self.queue = next;
        self.phase = Phase::Review;
        self.revision = id();
        Ok(())
    }

    fn result(&self, chat_enabled: bool) -> Value {
        let receipt = self
            .receipt
            .iter()
            .map(|r| json!({"source":r.target.card(),"error":r.error}))
            .collect::<Vec<_>>();
        let mut state = json!({"ok":true,"goal":self.goal,"phase":self.phase.name(),"revision":self.revision,
            "steps":self.queue.iter().map(Target::card).collect::<Vec<_>>(),
            "limit":LIMIT, "remaining":self.remaining(), "checkpoint":CHECKPOINT,"attempts":self.attempts,
            "interrupted":self.interrupted, "receipt":receipt,"enabled":chat_enabled,
            "routine":self.routine.as_ref().map(routines::Routine::label),
            "canSave":self.can_save(),"report":self.report});
        if self.phase != Phase::Running {
            state["evidence"] = json!(self.evidence.iter().map(Evidence::view).collect::<Vec<_>>());
            state["suggested"] = json!(self.proposals.iter().map(Target::card).collect::<Vec<_>>());
        }
        state
    }

    fn dispatch(&mut self, enabled: bool) -> Value {
        if self.queue.is_empty() || self.remaining() == 0 {
            self.phase = Phase::Done;
            self.queue.clear();
            self.suggest();
        } else if self.passed == CHECKPOINT {
            self.phase = Phase::Paused;
        }
        let mut result = self.result(enabled);
        if self.phase == Phase::Running {
            let ticket = id();
            self.attempts += 1;
            result["next"] = self.queue[0].request(&ticket);
            self.ticket = Some(ticket);
        }
        result
    }
    fn suggest(&mut self) {
        self.proposals.clear();
        if self.remaining() == 0 {
            return;
        }
        let mut links = self.evidence.iter().flat_map(|e| e.proposed.iter()).collect::<Vec<_>>();
        links.sort_by_key(|(score, _)| std::cmp::Reverse(*score));
        let mut seen = self
            .receipt
            .iter()
            .map(|r| r.target.url.as_str())
            .collect::<HashSet<_>>();
        for (_, link) in links {
            if seen.insert(&link.url) {
                self.proposals.push(link.clone());
                if self.proposals.len() == 12 {
                    break;
                }
            }
        }
    }

    fn finish_step(&mut self, store: &Store, p: &Value, enabled: bool) -> io::Result<Value> {
        if self.phase != Phase::Running || self.ticket.as_deref().is_none_or(|t| p["ticket"] != t) {
            return Err(stale());
        }
        let target = self.queue.front().ok_or_else(stale)?;
        if !target.matches(p) {
            return Err(stale());
        }
        let result = match p["failure"].as_str() {
            None => target.capture(p, &terms(&self.goal)),
            Some("changed") => Err(bad("The tab changed before it could be read")),
            Some("timeout") => Err(bad("This source took too long")),
            Some("redirect") => Err(bad("Redirect skipped. Review the final address separately.")),
            Some("auth") => Err(bad("Requires sign-in. Choose the open tab if appropriate.")),
            _ => Err(bad("No readable page. Try an open tab for large or dynamic sites.")),
        };
        let error = match result {
            Ok(src) => {
                self.evidence.push(src);
                None
            }
            Err(err) => Some(err.to_string()),
        };
        self.ticket = None;
        self.receipt.push(Receipt {
            target: self.queue.pop_front().ok_or_else(stale)?,
            error,
        });
        self.passed += 1;
        let result = self.dispatch(enabled);
        if self.phase == Phase::Done && self.routine.is_some() {
            self.record_run(store);
            return Ok(self.result(enabled));
        }
        Ok(result)
    }

    fn interrupt(&mut self, stop: bool) -> io::Result<()> {
        if self.phase != Phase::Running && !(stop && self.phase == Phase::Paused) {
            return Err(stale());
        }
        if self.ticket.take().is_some() {
            self.interrupted += 1;
        }
        self.revision = id();
        if stop || self.remaining() == 0 {
            self.phase = Phase::Stopped;
            self.queue.clear();
            self.suggest();
        } else {
            self.phase = Phase::Paused;
            self.queue.truncate(self.remaining());
        }
        Ok(())
    }

    fn export(&self, store: &Store, chat: &mut Chat, method: &str, p: &Value) -> io::Result<Value> {
        if !matches!(self.phase, Phase::Stopped | Phase::Done) {
            return Err(stale());
        }
        let keep = p["keep"].as_array().ok_or_else(stale)?;
        if keep.is_empty() || keep.len() > LIMIT * 3 {
            return Err(bad("Choose passages to include"));
        }
        let mut count = 0;
        let mut matched = 0;
        let mut note = String::new();
        let mut context = String::new();
        for src in &self.evidence {
            let quotes = src
                .quotes
                .iter()
                .filter(|q| keep.iter().any(|k| k == &q.id))
                .collect::<Vec<_>>();
            if quotes.is_empty() {
                continue;
            }
            count += 1;
            let source = &src.source;
            let label = if source.title.is_empty() {
                &source.host
            } else {
                &source.title
            };
            note.push_str(&format!("## {count}. {}\n\n", quote(label)));
            context.push_str(&format!("[{count}] {}\n", source.host));
            for q in quotes {
                matched += 1;
                let href = q.link.replace('(', "%28").replace(')', "%29");
                note.push_str(&format!(
                    "> {}\n\n[{}]({href})\n\n",
                    quote(&q.text),
                    quote(&source.host)
                ));
                context.push_str(&q.text);
                context.push_str("\n\n");
            }
        }
        if matched != keep.len() {
            return Err(stale());
        }
        if method == "chat" {
            let question = format!(
                "{}\n\nUse the selected evidence only. Cite each fact with its source number, point out differences, and say where evidence is missing.",
                self.goal
            );
            return chat.research(store, count, context, question);
        }
        let title = self.goal.replace(['/', '\\'], " ").chars().take(94).collect::<String>();
        let markdown = format!("{}\n\n{note}", quote(&self.goal));
        let reply = notes::call(
            store,
            "create",
            &json!({"title":format!("Research — {title}"),"markdown":markdown}),
        )?;
        Ok(json!({"ok":true,"id":reply["doc"]["id"]}))
    }

    fn call(&mut self, store: &Store, chat: &mut Chat, method: &str, p: &Value) -> io::Result<Value> {
        let enabled = chat.enabled(store);
        if method == "step" {
            return self.finish_step(store, p, enabled);
        }
        if p["revision"] != self.revision {
            return Err(stale());
        }
        match method {
            "routines" | "saveRoutine" | "editRoutine" | "loadRoutine" | "skipRoutine" | "deleteRoutine" => {
                return self.routines(store, method, p, enabled);
            }
            "reset" => *self = Self::new(self.owner, String::new()),
            "list" if matches!(self.phase, Phase::Ready | Phase::Stopped | Phase::Done) => {
                let rows = p["tabs"].as_array().ok_or_else(stale)?;
                let mut views = HashSet::new();
                let old = std::mem::take(&mut self.options);
                self.options = rows
                    .iter()
                    .take(MAX_TABS)
                    .filter_map(Target::tab)
                    .filter(|t| views.insert(t.view))
                    .map(|mut tab| {
                        if let Some(same) = old
                            .iter()
                            .find(|t| t.view == tab.view && t.url == tab.url && t.title == tab.title)
                        {
                            tab.key.clone_from(&same.key);
                        }
                        tab
                    })
                    .collect();
                return Ok(
                    json!({"ok":true,"tabs":self.options.iter().map(Target::card).collect::<Vec<_>>(),
                    "omitted":p["omitted"].as_u64().unwrap_or(0)+ (rows.len()-self.options.len()) as u64}),
                );
            }
            "plan" => self.prepare(p)?,
            "edit" if self.phase == Phase::Review => {
                self.routine = None;
                self.report = None;
                self.phase = if self.receipt.is_empty() {
                    Phase::Ready
                } else {
                    Phase::Done
                };
                self.queue.clear();
                self.revision = id();
            }
            "start" if self.phase == Phase::Review => {
                if let Some(routine) = &self.routine {
                    routine.current(store)?;
                }
                self.phase = Phase::Running;
                self.passed = 0;
                self.revision = id();
                return Ok(self.dispatch(enabled));
            }
            "resume" if self.phase == Phase::Paused => {
                if let Some(routine) = &self.routine {
                    routine.current(store)?;
                }
                self.phase = Phase::Running;
                self.passed = 0;
                self.revision = id();
                return Ok(self.dispatch(enabled));
            }
            "pause" | "stop" => self.interrupt(method == "stop")?,
            "note" | "chat" => return self.export(store, chat, method, p),
            _ => return Err(stale()),
        }
        Ok(self.result(enabled))
    }
}

#[derive(Default)]
pub(crate) struct Sessions {
    sessions: VecDeque<Session>,
    drafts: VecDeque<(String, Instant, String)>,
}

impl Sessions {
    pub(crate) fn call(&mut self, store: &Store, chat: &mut Chat, method: &str, p: &Value) -> io::Result<Value> {
        self.drafts.retain(|(_, at, _)| at.elapsed() < Duration::from_secs(60));
        if method == "due" {
            return routines::summary(store);
        }
        if method == "draft" {
            let mut goal = p["goal"].clone();
            if let Some(input) = p["input"].as_str() {
                let Some((_, question)) = crate::bar::research_input(input) else {
                    return Ok(json!({"ok":true}));
                };
                goal = json!(question);
            }
            let key = id();
            self.drafts.push_front((key.clone(), Instant::now(), task(&goal)?));
            self.drafts.truncate(4);
            return Ok(json!({"ok":true,"id":key}));
        }
        let owner = p["owner"].as_u64().filter(|n| *n != 0).ok_or_else(stale)?;
        self.sessions
            .retain(|s| s.updated.elapsed() < TTL && !(method == "close" && owner == s.owner));
        if method == "close" {
            return Ok(json!({"ok":true}));
        }
        let existing = self.sessions.iter().position(|s| s.owner == owner);
        let mut s = if let Some(index) = existing {
            self.sessions.remove(index).ok_or_else(stale)?
        } else if method == "init" {
            let draft = self
                .drafts
                .iter()
                .position(|(key, _, _)| p["draft"] == *key)
                .and_then(|i| self.drafts.remove(i))
                .map(|(_, _, text)| text)
                .unwrap_or_default();
            if self.sessions.len() >= 4 {
                let i = self
                    .sessions
                    .iter()
                    .rposition(|s| s.phase != Phase::Running)
                    .ok_or_else(|| bad("Finish another research task first"))?;
                self.sessions.remove(i);
            }
            Session::new(owner, draft)
        } else {
            return Err(stale());
        };
        s.updated = Instant::now();
        self.sessions.push_front(s);
        let current = &mut self.sessions[0];
        if method == "init" {
            return Ok(current.result(chat.enabled(store)));
        }
        current.call(store, chat, method, p)
    }
}

#[cfg(test)]
mod tests;
