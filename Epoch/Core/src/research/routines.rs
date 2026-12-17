/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Reusable, already-tested plans. A reminder is a local calendar entry.
//! There is no timer, browser navigation or network client in this module.

use super::{Evidence, LIMIT, MAX_TABS, Phase, Session, Store, Target, bad, fetchable, id, page_context, stale, task};
use crate::storage::read_bytes;
use jiff::Zoned;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::collections::HashSet;
use std::io;

const PATH: &str = "routines.json";
const MAX_BYTES: usize = 1024 * 1024;
const MAX_ENTRIES: usize = 32;

#[derive(Clone, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Reminder {
    days: Vec<i8>,
    time: String,
    paused: bool,
}

impl Reminder {
    fn clock(&self) -> io::Result<(i8, i8)> {
        let invalid = || bad("Choose at least one weekday and a time in HH:MM format");
        let b = self.time.as_bytes();
        if self.days.is_empty()
            || self.days.len() > 7
            || self.days.iter().any(|d| !(1..=7).contains(d))
            || self.days.windows(2).any(|p| p[0] >= p[1])
            || b.len() != 5
            || b[2] != b':'
            || !b[..2].iter().chain(&b[3..]).all(u8::is_ascii_digit)
        {
            return Err(invalid());
        }
        let hour = (b[0] - b'0') * 10 + b[1] - b'0';
        let minute = (b[3] - b'0') * 10 + b[4] - b'0';
        if hour > 23 || minute > 59 {
            return Err(invalid());
        }
        Ok((hour as i8, minute as i8))
    }

    // Use local calendar days so a weekly review keeps its wall time over
    // DST. Jiff resolves a gap forward and chooses the first repeated time.
    fn occurrences(&self, now: &Zoned) -> (Option<i64>, Option<i64>) {
        let Ok((hour, minute)) = self.clock() else {
            return (None, None);
        };
        if self.paused {
            return (None, None);
        }
        let today = now.date();
        let ms = now.timestamp().as_millisecond();
        let at = |date: jiff::civil::Date| {
            if !self.days.contains(&date.weekday().to_monday_one_offset()) {
                return None;
            }
            date.at(hour, minute, 0, 0)
                .to_zoned(now.time_zone().clone())
                .ok()
                .map(|t| t.timestamp().as_millisecond())
        };
        let last = std::iter::successors(Some(today), |d| d.yesterday().ok())
            .take(8)
            .filter_map(at)
            .find(|&t| t <= ms);
        let next = std::iter::successors(Some(today), |d| d.tomorrow().ok())
            .take(8)
            .filter_map(at)
            .find(|&t| t > ms);
        (last, next)
    }
}

fn reminder(p: &Value) -> io::Result<Option<Reminder>> {
    let value = p.get("reminder").cloned().ok_or_else(stale)?;
    let reminder: Option<Reminder> =
        serde_json::from_value(value).map_err(|_| bad("Check the days and time for this reminder"))?;
    if let Some(schedule) = &reminder {
        schedule.clock()?;
    }
    Ok(reminder)
}

fn name(input: &str) -> io::Result<String> {
    let v = input.trim();
    if v.is_empty()
        || v.chars().count() > 70
        || v.chars()
            .any(|c| c.is_control() || matches!(c, '\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'))
    {
        return Err(bad("Give your routine a name up to 70 characters long"));
    }
    Ok(v.to_owned())
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Source {
    url: String,
    tab: bool,
    digest: [u8; 32],
}

impl Source {
    fn from_read(row: &Evidence) -> Self {
        // Compare the exact passages displayed, not the ephemeral selection
        // IDs, title, links or changing footer of a document.
        let mut hash = Sha256::new();
        for passage in &row.quotes {
            hash.update((passage.text.len() as u64).to_le_bytes());
            hash.update(passage.text.as_bytes());
        }
        Self {
            url: row.source.url.clone(),
            tab: row.source.view.is_some(),
            digest: hash.finalize().into(),
        }
    }

    fn valid(&self) -> bool {
        if self.tab {
            page_context::may_share(&self.url, "").is_ok() && page_context::restorable(&self.url).is_some()
        } else {
            fetchable(&self.url).is_some_and(|url| url.as_str() == self.url)
        }
    }

    fn resolve(&self, tabs: &[Target]) -> io::Result<Target> {
        if !self.tab {
            return fetchable(&self.url).and_then(|u| Target::link(u, "")).ok_or_else(stale);
        }
        let mut matching = tabs.iter().filter(|tab| tab.url == self.url);
        let row = matching
            .next()
            .ok_or_else(|| bad("Open the listed tabs in this window and try again. Epoch Next won’t fetch a missing tab."))?;
        if matching.next().is_some() {
            return Err(bad(
                "More than one tab has that address. Keep one copy in this window before reviewing.",
            ));
        }
        Ok(row.clone())
    }
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Routine {
    id: String,
    version: String,
    name: String,
    goal: String,
    sources: Vec<Source>,
    reminder: Option<Reminder>,
    checked: i64,
    acknowledged: i64,
    runs: u32,
}

impl Routine {
    pub(super) fn label(&self) -> Value {
        json!({"id":self.id,"name":self.name,"checked":self.checked,"runs":self.runs})
    }

    fn due(&self, now: &Zoned) -> (bool, Option<i64>) {
        let Some(reminder) = &self.reminder else {
            return (false, None);
        };
        let (last, next) = reminder.occurrences(now);
        (last.is_some_and(|t| t > self.acknowledged), next)
    }

    fn card(&self, now: &Zoned) -> Value {
        let (due, next) = self.due(now);
        let sources = self
            .sources
            .iter()
            .map(|s| json!({"url":s.url,"tab":s.tab}))
            .collect::<Vec<_>>();
        json!({"id":self.id,"version":self.version,"name":self.name,"goal":self.goal,"sources":sources,
            "reminder":self.reminder,"checked":self.checked,"runs":self.runs,"due":due,"nextDue":next})
    }

    pub(super) fn current(&self, store: &Store) -> io::Result<()> {
        Book::read(store)?.index(&self.id, &self.version)?;
        Ok(())
    }
}

#[derive(Default, Serialize, Deserialize)]
#[serde(transparent)]
struct Book(Vec<Routine>);

impl Book {
    fn validate(&self) -> io::Result<()> {
        let mut ids = HashSet::new();
        let mut names = HashSet::new();
        let key = |k: &str| k.len() == 32 && k.bytes().all(|b| b.is_ascii_hexdigit());
        if self.0.len() > MAX_ENTRIES {
            return Err(bad("Keep up to 32 routines"));
        }
        for r in &self.0 {
            let mut addresses = HashSet::new();
            if !key(&r.id)
                || !key(&r.version)
                || !ids.insert(&r.id)
                || r.runs == 0
                || r.checked <= 0
                || r.acknowledged <= 0
                || name(&r.name)? != r.name
                || task(&json!(r.goal))? != r.goal
                || r.sources.is_empty()
                || r.sources.len() > LIMIT
                || r.sources.iter().any(|s| !s.valid() || !addresses.insert(&s.url))
            {
                return Err(bad("Couldn’t validate saved routines"));
            }
            if !names.insert(r.name.to_lowercase()) {
                return Err(bad("Choose a different routine name"));
            }
            if let Some(reminder) = &r.reminder {
                reminder.clock()?;
            }
        }
        Ok(())
    }

    fn read(store: &Store) -> io::Result<Self> {
        let Some(bytes) = read_bytes(store, PATH, MAX_BYTES)? else {
            return Ok(Self::default());
        };
        let book: Self = serde_json::from_slice(&bytes).map_err(|_| bad("Couldn’t read saved routines"))?;
        book.validate()?;
        Ok(book)
    }

    fn write(&self, store: &Store) -> io::Result<()> {
        self.validate()?;
        let bytes = serde_json::to_vec(self)?;
        if bytes.len() > MAX_BYTES {
            return Err(bad("Make room by deleting a routine first"));
        }
        store.write_bytes_no_backup(PATH, &bytes)
    }

    fn index(&self, id: &str, version: &str) -> io::Result<usize> {
        self.0
            .iter()
            .position(|r| r.id == id && r.version == version)
            .ok_or_else(|| bad("This routine changed. Reopen Routines to see the latest version."))
    }

    fn selected(&self, p: &Value) -> io::Result<usize> {
        self.index(
            p["id"].as_str().ok_or_else(stale)?,
            p["version"].as_str().ok_or_else(stale)?,
        )
    }

    fn list(&self, now: &Zoned) -> Value {
        let mut rows = self.0.iter().map(|r| r.card(now)).collect::<Vec<_>>();
        rows.sort_by_cached_key(|r| {
            (
                r["due"] != true,
                r["nextDue"].as_i64().unwrap_or(i64::MAX),
                r["name"].as_str().unwrap_or("").to_lowercase(),
            )
        });
        json!({"ok":true,"items":rows, "due":rows.iter().filter(|r|r["due"]==true).count()})
    }
}

// A native menu or badge may show a count without opening the routine library.
pub(super) fn summary(store: &Store) -> io::Result<Value> {
    let now = Zoned::now();
    let mut due = 0;
    let mut next = None;
    for routine in Book::read(store)?.0 {
        let (ready, upcoming) = routine.due(&now);
        due += usize::from(ready);
        next = next.into_iter().chain(upcoming).min();
    }
    Ok(json!({"ok":true,"due":due,"nextDue":next}))
}

impl Session {
    pub(super) fn can_save(&self) -> bool {
        self.routine.is_none() && self.complete()
    }

    fn complete(&self) -> bool {
        self.phase == Phase::Done
            && !self.receipt.is_empty()
            && self.queue.is_empty()
            && self.ticket.is_none()
            && self.interrupted == 0
            && self.attempts == self.receipt.len()
            && self.receipt.len() == self.evidence.len()
            && self.receipt.iter().zip(&self.evidence).all(|(r, e)| {
                r.error.is_none()
                    && r.target.url == e.source.url
                    && r.target.view == e.source.view
                    && !e.quotes.is_empty()
            })
    }

    fn reload(&mut self, r: Routine, p: &Value) -> io::Result<()> {
        if matches!(self.phase, Phase::Running | Phase::Paused) {
            return Err(bad("Finish or stop your current review first"));
        }
        let rows = p["tabs"].as_array().ok_or_else(stale)?;
        let tabs = rows.iter().take(MAX_TABS).filter_map(Target::tab).collect::<Vec<_>>();
        let mut next = Self::new(self.owner, r.goal.clone());
        for source in &r.sources {
            let item = source.resolve(&tabs)?;
            if item.view.is_some() {
                next.options.push(item.clone());
            }
            next.queue.push_back(item);
        }
        next.routine = Some(r);
        next.phase = Phase::Review;
        *self = next;
        Ok(())
    }

    pub(super) fn routines(&mut self, store: &Store, method: &str, p: &Value, enabled: bool) -> io::Result<Value> {
        let now = Zoned::now();
        let ms = now.timestamp().as_millisecond();
        let mut book = Book::read(store)?;
        if method == "routines" {
            return Ok(book.list(&now));
        }
        if matches!(self.phase, Phase::Running | Phase::Paused) {
            return Err(bad("Finish or stop this research before changing routines"));
        }
        if method == "saveRoutine" {
            if !self.can_save() {
                return Err(bad(
                    "Complete every source without skips or interruptions before saving a routine",
                ));
            }
            let r = Routine {
                id: id(),
                version: id(),
                name: name(p["name"].as_str().unwrap_or(""))?,
                goal: self.goal.clone(),
                sources: self.evidence.iter().map(Source::from_read).collect(),
                reminder: reminder(p)?,
                checked: ms,
                acknowledged: ms,
                runs: 1,
            };
            book.0.push(r.clone());
            book.write(store)?;
            self.routine = Some(r);
            self.revision = id();
            return Ok(self.result(enabled));
        }
        let at = book.selected(p)?;
        if method == "loadRoutine" {
            self.reload(book.0.swap_remove(at), p)?;
            return Ok(self.result(enabled));
        }
        let selected = &mut book.0[at];
        let current = self.routine.as_ref().is_some_and(|r| r.id == selected.id);
        match method {
            "deleteRoutine" => {
                book.0.remove(at);
            }
            "editRoutine" => {
                let updated = reminder(p)?;
                // Renaming alone must not dismiss a due review.
                if selected.reminder != updated {
                    selected.acknowledged = ms;
                }
                selected.reminder = updated;
                selected.name = name(p["name"].as_str().unwrap_or(""))?;
                selected.version = id();
            }
            "skipRoutine" if selected.due(&now).0 => {
                selected.acknowledged = ms;
                selected.version = id();
            }
            _ => return Err(stale()),
        }
        book.write(store)?;
        let mut result = book.list(&now);
        if current {
            if self.phase == Phase::Review {
                // Invalidate a pending plan when its metadata or consent changes.
                *self = Self::new(self.owner, String::new());
            } else {
                self.routine = (method != "deleteRoutine").then(|| book.0[at].clone());
                self.revision = id();
            }
            result["state"] = self.result(enabled);
        }
        Ok(result)
    }

    fn update_baseline(&mut self, store: &Store) -> io::Result<Value> {
        if !self.complete() {
            return Err(bad(
                "Some reads were skipped or interrupted. The last successful check is unchanged.",
            ));
        }
        let previous = self.routine.as_ref().ok_or_else(stale)?;
        let mut book = Book::read(store)?;
        let index = book.index(&previous.id, &previous.version)?;
        let record = &mut book.0[index];
        let readings = self.evidence.iter().map(Source::from_read).collect::<Vec<_>>();
        if record.goal != self.goal
            || record.sources.len() != readings.len()
            || record
                .sources
                .iter()
                .zip(&readings)
                .any(|(a, b)| a.url != b.url || a.tab != b.tab)
        {
            return Err(stale());
        }
        let changed = record
            .sources
            .iter()
            .zip(&readings)
            .map(|(a, b)| a.digest != b.digest)
            .collect::<Vec<_>>();
        let checked = record.checked;
        record.sources = readings;
        record.runs = record.runs.saturating_add(1);
        record.checked = Zoned::now().timestamp().as_millisecond();
        record.acknowledged = record.checked;
        record.version = id();
        book.write(store)?;
        self.routine = Some(book.0.swap_remove(index));
        Ok(json!({"changed":changed,"previous":checked}))
    }

    pub(super) fn record_run(&mut self, store: &Store) {
        self.report = Some(
            self.update_baseline(store)
                .unwrap_or_else(|e| json!({"error":e.to_string()})),
        );
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn local_review_handles_week_boundaries_dst_gaps_and_folds_once() {
        let parse = |s: &str| s.parse::<Zoned>().unwrap();
        let stamp = |s: &str| Some(parse(s).timestamp().as_millisecond());
        let mut schedule = Reminder {
            days: vec![7],
            time: "01:30".into(),
            paused: false,
        };
        let march = parse("2026-03-28T12:00[Europe/Lisbon]");
        assert_eq!(
            schedule.occurrences(&march),
            (
                stamp("2026-03-22T01:30+00:00[Europe/Lisbon]"),
                stamp("2026-03-29T02:30+01:00[Europe/Lisbon]")
            )
        );
        let october = parse("2026-10-25T01:12+00:00[Europe/Lisbon]");
        assert_eq!(
            schedule.occurrences(&october),
            (
                stamp("2026-10-25T01:30+01:00[Europe/Lisbon]"),
                stamp("2026-11-01T01:30+00:00[Europe/Lisbon]")
            )
        );
        schedule.paused = true;
        assert_eq!(schedule.occurrences(&march), (None, None));
        for time in ["19:60", "24:00", "7:30", "👋.", "+4:20", "00:0a"] {
            schedule.time = time.into();
            assert!(schedule.clock().is_err());
        }
    }
}
