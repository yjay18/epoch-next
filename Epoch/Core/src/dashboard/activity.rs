/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Compact daily aggregates. A running timer is the source of truth until
//! its next successful transition. Crossing zero never needs a wake-up or
//! a background write. Even a crash after a long pause cannot count it twice.
use super::{Timer, id, invalid, text, valid_id};
use jiff::{
    Timestamp,
    civil::{Date, date},
    tz::TimeZone,
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;

const MAX_HABITS: usize = 8;
const DAYS: i32 = 400;
const WEEKS: i32 = 12;
const FOCUS: &str = "Focus sessions";

fn local(ms: u64, zone: &TimeZone) -> io::Result<Date> {
    i64::try_from(ms)
        .ok()
        .and_then(|t| Timestamp::from_millisecond(t).ok())
        .map(|t| t.to_zoned(zone.clone()).date())
        .ok_or_else(|| invalid("Check the date on this device"))
}

// Store the ordinal of a civil date, never elapsed 24 hour windows. A check-in
// on a 23-hour Sunday stays a Sunday, including when the owner travels.
fn ordinal(day: Date) -> i32 {
    (day.duration_since(date(1970, 1, 1)).as_secs() / 86400) as i32
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Habit {
    id: String,
    name: String,
    days: Vec<i32>,
}

#[derive(Default, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Focus {
    day: i32,
    sessions: u16,
    minutes: u32,
    partial: u32,
}

#[derive(Default, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Activity {
    habits: Vec<Habit>,
    focus: Vec<Focus>,
}

fn valid_days(days: impl Iterator<Item = i32>) -> bool {
    let mut previous = -2;
    let mut first = None;
    for day in days {
        if day <= previous || day > ordinal(Date::MAX) || day - *first.get_or_insert(day) >= DAYS {
            return false;
        }
        previous = day;
    }
    true
}

fn summary(id: &str, name: &str, active: &[i32], today: i32) -> Value {
    let mut previous = i32::MIN / 2;
    let (mut current, mut best) = (0, 0);
    for &day in active.iter().filter(|&&d| d > today - DAYS && d <= today) {
        current = if previous == day - 1 { current + 1 } else { 1 };
        previous = day;
        best = best.max(current);
    }
    if previous < today - 1 {
        current = 0;
    }
    let marks = (today + 1 - WEEKS * 7..=today)
        .map(|d| active.binary_search(&d).is_ok())
        .collect::<Vec<_>>();
    let recent = marks.iter().rev().take(7).filter(|&&set| set).count();
    let month = marks.iter().rev().take(28).filter(|&&set| set).count();
    json!({"id":id,"name":name,"marks":marks,"week":recent,"month":month,"current":current,"best":best})
}

impl Activity {
    pub(super) fn empty(&self) -> bool {
        self.habits.is_empty() && self.focus.is_empty()
    }

    pub(super) fn valid(&self) -> bool {
        self.habits.len() <= MAX_HABITS
            && self.habits.iter().enumerate().all(|(i, h)| {
                valid_id(&h.id)
                    && text(&h.name, 80)
                    && self.unique(&h.name, i)
                    && self.habits[..i].iter().all(|x| x.id != h.id)
                    && h.days.len() <= DAYS as usize
                    && valid_days(h.days.iter().copied())
            })
            && self.focus.len() <= DAYS as usize
            && valid_days(self.focus.iter().map(|f| f.day))
            && self.focus.iter().all(|f| {
                let count = u32::from(f.sessions);
                f.minutes >= count * 5 && f.minutes <= count * 240 && f.partial <= 86400
            })
    }

    fn unique(&self, name: &str, skip: usize) -> bool {
        let lower = name.to_lowercase();
        lower != FOCUS.to_lowercase()
            && !self
                .habits
                .iter()
                .enumerate()
                .any(|(i, h)| i != skip && h.name.to_lowercase() == lower)
    }

    pub(super) fn change(&mut self, method: &str, p: &Value, now: u64) -> io::Result<()> {
        self.edit(method, p, local(now, &TimeZone::system())?)
    }

    fn edit(&mut self, method: &str, p: &Value, today: Date) -> io::Result<()> {
        if method == "habitAdd" && self.habits.len() >= MAX_HABITS {
            return Err(invalid("Keep up to eight habits on each dashboard"));
        }
        let index = if method == "habitAdd" {
            self.habits.len()
        } else {
            self.habits
                .iter()
                .position(|h| p["item"] == h.id)
                .ok_or_else(|| invalid("Choose a habit to change"))?
        };
        match method {
            "habitAdd" | "habitRename" => {
                let name = p["name"].as_str().unwrap_or("").trim();
                if !text(name, 80) || !self.unique(name, index) {
                    return Err(invalid("Choose a unique habit name of 1 to 80 characters"));
                }
                if method == "habitAdd" {
                    self.habits.push(Habit {
                        id: id(),
                        name: name.into(),
                        days: vec![],
                    });
                } else {
                    self.habits[index].name = name.into();
                }
            }
            "habitToggle" => {
                let day = std::iter::successors(Some(today), |d| d.yesterday().ok())
                    .take(7)
                    .find(|d| p["day"] == d.to_string())
                    .ok_or_else(|| invalid("Choose a day from the past week"))?;
                let day = ordinal(day);
                let days = &mut self.habits[index].days;
                // Keep later check-ins across a time-zone change. Never delete
                // future marks if the system clock moved back.
                let end = ordinal(today).max(*days.last().unwrap_or(&day));
                if day <= end - DAYS {
                    return Err(invalid("Check the date on this device"));
                }
                days.retain(|d| *d > end - DAYS);
                match days.binary_search(&day) {
                    Ok(i) => {
                        days.remove(i);
                    }
                    Err(i) => days.insert(i, day),
                }
            }
            "habitRemove" => {
                self.habits.remove(index);
            }
            _ => return Err(invalid("Unknown habit action")),
        }
        Ok(())
    }

    pub(super) fn record(&mut self, timer: &Timer, p: &Value, now: u64) -> io::Result<()> {
        if p["command"] == "pause" || (p["command"] == "start" && timer.remaining(now) > 0) {
            return Ok(());
        }
        Self::collect(&mut self.focus, timer, now, &TimeZone::system())
    }

    fn collect(focus: &mut Vec<Focus>, timer: &Timer, now: u64, zone: &TimeZone) -> io::Result<()> {
        let remaining = timer.remaining(now);
        let minutes = (timer.minutes * 60000 - remaining) / 60000;
        if minutes == 0 {
            return Ok(());
        }
        let finished = timer.until.is_some() && remaining == 0;
        let day = ordinal(local(timer.until.unwrap_or(now).min(now), zone)?);
        let last = day.max(focus.last().map_or(day, |f| f.day));
        if day <= last - DAYS {
            return Ok(());
        }
        focus.retain(|f| f.day > last - DAYS);
        let i = focus.binary_search_by_key(&day, |f| f.day).unwrap_or_else(|i| {
            focus.insert(
                i,
                Focus {
                    day,
                    ..Focus::default()
                },
            );
            i
        });
        let f = &mut focus[i];
        if finished && f.sessions < u16::MAX {
            f.sessions += 1;
            f.minutes += minutes as u32;
        } else if !finished {
            f.partial = (f.partial + minutes as u32).min(86400);
        }
        Ok(())
    }

    pub(super) fn read(&self, timer: &Timer, now: u64) -> io::Result<Value> {
        self.frame(timer, now, &TimeZone::system())
    }

    fn frame(&self, timer: &Timer, now: u64, zone: &TimeZone) -> io::Result<Value> {
        let date = local(now, zone)?;
        let today = ordinal(date);
        let mut focus = self.focus.clone();
        if timer.until.is_some() && timer.remaining(now) == 0 {
            Self::collect(&mut focus, timer, now, zone)?;
        }
        let active = focus
            .iter()
            .filter(|f| f.sessions > 0)
            .map(|f| f.day)
            .collect::<Vec<_>>();
        let mut rows = self
            .habits
            .iter()
            .map(|h| summary(&h.id, &h.name, &h.days, today))
            .collect::<Vec<_>>();
        rows.push(summary("focus", FOCUS, &active, today));
        let mut days = Vec::new();
        let (mut minutes, mut sessions, mut partial) = (0, 0, 0);
        for d in std::iter::successors(Some(date), |d| d.yesterday().ok()).take((WEEKS * 7) as usize) {
            let n = ordinal(d);
            let f = focus.binary_search_by_key(&n, |f| f.day).ok().map(|i| &focus[i]);
            let (time, count, short) = f.map_or((0, 0, 0), |f| (f.minutes, u32::from(f.sessions), f.partial));
            if days.len() < 7 {
                minutes += time;
                sessions += count;
                partial += short;
            }
            days.push(json!({"id":d.to_string(), "name":d.strftime("%a").to_string(), "label":d.strftime("%a, %d %b").to_string(),
                "minutes":time,"sessions":count,"partial":short}));
        }
        days.reverse();
        Ok(
            json!({"ok":true,"days":days,"items":rows,"full":self.habits.len()>=MAX_HABITS,
            "sessions":sessions,"minutes":minutes,"partial":partial,"refresh":timer.until.filter(|t|*t>now).map(|t|t-now+40)}),
        )
    }
}

#[cfg(test)]
mod tests;
