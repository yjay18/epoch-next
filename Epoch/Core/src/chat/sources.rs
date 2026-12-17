/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One native picker for this profile. A Chat document never gets a directory
//! listing or a list of tabs. It gets an unsent preview only after the user
//! checks individual sources in the trusted native dialog.
use super::{Chat, Context, MAX_CONTEXT, bad, id, invalid, now};
use crate::compare::Candidate;
use crate::page_context::display_text;
use crate::{reading, storage::Store};
use serde_json::{Value, json};
use std::io;
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use std::thread::JoinHandle;
use std::time::{Duration, Instant};

mod library;
#[cfg(test)]
mod tests;

const LIMIT: usize = 6;
const MAX_TABS: usize = 256;
const VALID_FOR: Duration = Duration::from_secs(300);

fn changed() -> io::Error {
    invalid("A source changed or closed. Open the picker and check your selection again.")
}

#[derive(Clone)]
enum Item {
    Tab(Candidate),
    Saved(library::Saved),
}

struct Entry {
    key: String,
    kind: &'static str,
    title: String,
    detail: String,
    search: String,
    item: Item,
}

impl Entry {
    fn new(kind: &'static str, mut title: String, detail: String, item: Item) -> Self {
        if title.is_empty() {
            title = "Untitled".into();
        }
        let search = format!("{title} {detail}").to_lowercase();
        Self {
            key: id(),
            kind,
            title,
            detail,
            search,
            item,
        }
    }
}

#[derive(Default)]
struct Catalog {
    rows: Vec<Entry>,
    partial: bool,
}

impl Catalog {
    fn new(p: &Value) -> io::Result<Self> {
        if p["private"] != false {
            return Err(bad());
        }
        let mut catalog = Self::default();
        let tabs = p["tabs"].as_array().filter(|v| v.len() <= MAX_TABS).ok_or_else(bad)?;
        for row in tabs {
            let Some(tab) = Candidate::new_for_chat(row) else { continue };
            let kind = if row["current"] == true { "This tab" } else { "Tab" };
            let group = display_text(row["group"].as_str().unwrap_or_default(), 40);
            let mut detail = format!("{kind} · {}", tab.host);
            if !group.is_empty() {
                detail.push_str(" · ");
                detail.push_str(&group);
            }
            catalog.rows.push(Entry::new(
                "tab",
                display_text(tab.label(), 136),
                detail,
                Item::Tab(tab),
            ));
        }
        Ok(catalog)
    }

    fn filter(&self, p: &Value) -> io::Result<Value> {
        let kind = p["kind"].as_str().unwrap_or("all");
        if !matches!(kind, "all" | "tab" | "note" | "reading") {
            return Err(bad());
        }
        let query = display_text(p["query"].as_str().unwrap_or_default(), 120).to_lowercase();
        let terms: Vec<_> = query.split_whitespace().take(12).collect();
        let matches = self.rows.iter().filter(|entry| {
            (kind == "all" || kind == entry.kind) && terms.iter().all(|term| entry.search.contains(term))
        });
        let rows: Vec<_> = matches
            .map(|entry| {
                json!({"key":entry.key,"kind":entry.kind,
            "title":entry.title,"detail":entry.detail})
            })
            .collect();
        Ok(json!({"ok":true,"rows":rows,"partial":self.partial,"max":LIMIT}))
    }

    fn choose(&self, p: &Value) -> io::Result<Vec<Choice>> {
        let keys = p["keys"]
            .as_array()
            .filter(|k| (1..=LIMIT).contains(&k.len()))
            .ok_or_else(bad)?;
        let mut seen = std::collections::HashSet::new();
        keys.iter()
            .map(|key| {
                let key = key.as_str().filter(|s| seen.insert(*s)).ok_or_else(bad)?;
                let entry = self.rows.iter().find(|row| row.key == key).ok_or_else(changed)?;
                Ok(match &entry.item {
                    Item::Tab(tab) => Choice::Next(tab.clone()),
                    Item::Saved(file) => Choice::File(file.clone()),
                })
            })
            .collect()
    }
}

enum Choice {
    Next(Candidate),
    File(library::Saved),
    Text(Part),
}

struct Part {
    label: String,
    text: String,
    short: bool,
    account: bool,
}

impl Part {
    fn new(label: String, text: String, short: bool) -> io::Result<Self> {
        // Keep ordinary whitespace for quoted passages but discard formatting
        // controls that could obscure the contents of the approval preview.
        let mut text = text
            .trim()
            .chars()
            .filter(|&c| {
                matches!(c, '\n' | '\t')
                    || (!c.is_control()
                        && !matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'|'\u{200b}'..='\u{200f}'))
            })
            .collect::<String>();
        if text.trim().is_empty() {
            return Err(invalid("One source has no readable text. Choose another source."));
        }
        let short = short || text.len() > MAX_CONTEXT;
        text.truncate(text.floor_char_boundary(MAX_CONTEXT));
        Ok(Self {
            label,
            text,
            short,
            account: false,
        })
    }

    fn tab(tab: &Candidate, p: &Value) -> io::Result<Self> {
        if p["url"] != tab.url || p["title"] != tab.title || p["view"] != tab.view {
            return Err(changed());
        }
        let article = reading::Article::from_capture(p)?;
        if article.sensitive {
            return Err(invalid(
                "A selected tab contains private fields or could not be fully checked.",
            ));
        }
        let (host, text, partial) = article.context();
        let mut part = Self::new(format!("Tab · {host}"), text, partial)?;
        part.account = tab.account;
        Ok(part)
    }
}

fn compose(mut parts: Vec<Part>, owner: u64) -> io::Result<Context> {
    let count = parts.len();
    let account = parts.iter().any(|p| p.account);
    let mut available = MAX_CONTEXT;
    for (i, part) in parts.iter_mut().enumerate() {
        part.label = format!("{}[{}] {}\n", if i == 0 { "" } else { "\n\n" }, i + 1, part.label);
        available = available.checked_sub(part.label.len()).ok_or_else(bad)?;
    }
    // Reserve room for every source. Divide any bytes a shorter source
    // doesn't need among longer ones, independently of selection order.
    let mut sizes: Vec<_> = parts.iter().map(|p| p.text.len()).collect();
    sizes.sort_unstable();
    let mut cap = 0;
    for (i, size) in sizes.into_iter().enumerate() {
        cap = available / (count - i);
        if size >= cap {
            break;
        }
        available -= size;
    }
    let mut partial = false;
    let mut text = String::new();
    for part in parts {
        let boundary = part.text.floor_char_boundary(cap);
        let excerpt = part.text[..boundary].trim_end();
        if excerpt.is_empty() {
            return Err(bad());
        }
        partial |= part.short || boundary < part.text.len();
        text.push_str(&part.label);
        text.push_str(excerpt);
    }
    Ok(Context {
        id: id(),
        owner: Some(owner),
        filename: None,
        image: None,
        shown_pages: None,
        total_pages: None,
        host: if count == 1 {
            "1 source".into()
        } else {
            format!("{count} sources")
        },
        text,
        kind: "sources",
        partial,
        account,
        draft: None,
        created: now(),
        approved: None,
    })
}

enum Work {
    Catalog(Catalog),
    Preview(Context),
}

enum Phase {
    Working(JoinHandle<io::Result<Work>>),
    Ready(Catalog),
    Reading(Vec<Choice>),
}

pub(super) struct Picker {
    owner: u64,
    ticket: String,
    phase: Phase,
    started: Instant,
    cancelled: Arc<AtomicBool>,
}

impl Drop for Picker {
    fn drop(&mut self) {
        self.cancelled.store(true, Ordering::Relaxed);
    }
}

fn background(f: impl FnOnce() -> io::Result<Work> + Send + 'static) -> io::Result<Phase> {
    Ok(Phase::Working(
        std::thread::Builder::new()
            .name("epoch-sources".to_owned())
            .spawn(f)
            .map_err(|_| invalid("Could not start the local source picker."))?,
    ))
}

impl Picker {
    fn advance(&mut self, store: &Store, choices: Vec<Choice>) -> io::Result<Value> {
        if let Some(tab) = choices
            .iter()
            .find_map(|v| if let Choice::Next(tab) = v { Some(tab) } else { None })
        {
            let next = json!({"step":tab.id,"view":tab.view,"url":tab.url,"title":tab.title});
            self.phase = Phase::Reading(choices);
            return Ok(json!({"ok":true,"next":next}));
        }
        let store = store.clone();
        let owner = self.owner;
        let cancel = self.cancelled.clone();
        self.phase = background(move || {
            let parts = choices
                .into_iter()
                .map(|part| {
                    if cancel.load(Ordering::Relaxed) {
                        return Err(changed());
                    }
                    match part {
                        Choice::Next(_) => Err(changed()),
                        Choice::Text(part) => Ok(part),
                        Choice::File(source) => source.load(&store),
                    }
                })
                .collect::<io::Result<Vec<_>>>()?;
            Ok(Work::Preview(compose(parts, owner)?))
        })?;
        Ok(json!({"ok":true,"pending":true}))
    }
}

impl Chat {
    pub(super) fn pick(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        let owner = p["owner"].as_u64().filter(|n| *n > 0).ok_or_else(bad)?;
        if self.picker.as_ref().is_some_and(|s| s.started.elapsed() > VALID_FOR) {
            self.picker = None;
        }
        if method == "sourceStart" {
            if self.picker.is_some() {
                return Err(invalid("Close the open source picker first."));
            }
            let mut catalog = Catalog::new(p)?;
            let store = store.clone();
            let cancelled = Arc::new(AtomicBool::new(false));
            let stop = cancelled.clone();
            let phase = background(move || {
                library::collect(&mut catalog, &store, &stop)?;
                Ok(Work::Catalog(catalog))
            })?;
            let ticket = id();
            self.picker = Some(Picker {
                owner,
                ticket: ticket.clone(),
                phase,
                started: Instant::now(),
                cancelled,
            });
            return Ok(json!({"ok":true,"pending":true,"ticket":ticket}));
        }
        if !self
            .picker
            .as_ref()
            .is_some_and(|s| s.owner == owner && p["ticket"] == s.ticket)
        {
            return Err(changed());
        }
        let mut picker = self.picker.take().ok_or_else(changed)?;
        if method == "sourceCancel" {
            return Ok(json!({"ok":true}));
        }
        let phase = std::mem::replace(&mut picker.phase, Phase::Ready(Catalog::default()));
        let reply = match (method, phase) {
            ("sourcePoll", Phase::Working(job)) if !job.is_finished() => {
                picker.phase = Phase::Working(job);
                json!({"ok":true,"pending":true})
            }
            ("sourcePoll", Phase::Working(job)) => match job.join().map_err(|_| changed())?? {
                Work::Catalog(catalog) => {
                    let result = catalog.filter(p)?;
                    picker.phase = Phase::Ready(catalog);
                    result
                }
                Work::Preview(context) => return Ok(self.attach_local(context, owner)),
            },
            ("sourceFind", Phase::Ready(catalog)) => {
                let result = catalog.filter(p)?;
                picker.phase = Phase::Ready(catalog);
                result
            }
            ("sourceChoose", Phase::Ready(catalog)) => picker.advance(store, catalog.choose(p)?)?,
            ("sourceRead", Phase::Reading(mut choices)) => {
                let item = choices
                    .iter_mut()
                    .find(|it| matches!(it, Choice::Next(_)))
                    .ok_or_else(changed)?;
                let Choice::Next(tab) = item else {
                    return Err(changed());
                };
                if p["step"] != tab.id {
                    return Err(changed());
                }
                *item = Choice::Text(Part::tab(tab, p)?);
                picker.advance(store, choices)?
            }
            _ => return Err(changed()),
        };
        self.picker = Some(picker);
        Ok(reply)
    }

    pub(super) fn release_picker(&mut self, owner: u64) {
        if self.picker.as_ref().is_some_and(|s| s.owner == owner) {
            self.picker = None;
        }
    }
}
