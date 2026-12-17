/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local, one-shot reminders for regular tabs. Creating a dormant tab and
//! retiring its reminder are separate steps. If delivery is interrupted the
//! next pass can reconcile it against the tabs the window actually has.
#[cfg(test)]
mod tests;

use crate::page_context;
use crate::storage::{Store, read_bytes};
use jiff::{Timestamp, Zoned, civil::DateTime};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use uuid::Uuid;

const FILE: &str = "snoozed.json";
const MAX: usize = 500;
const BYTES: usize = 1024 * 1024;
const HOUR: i64 = 3_600_000;

fn error(message: &'static str) -> io::Error {
    io::Error::other(message)
}

fn damaged() -> io::Error {
    error("Could not read the snoozed tabs. The existing list was left in place.")
}

fn expired() -> io::Error {
    error("This reminder changed. Open Snoozed tabs again.")
}

fn invalid_time() -> io::Error {
    error("Choose a future time within the next two years.")
}

fn key() -> String {
    Uuid::new_v4().simple().to_string()
}

fn valid_key(s: &str) -> bool {
    s.len() == 32 && s.bytes().all(|c| c.is_ascii_hexdigit() && !c.is_ascii_uppercase())
}

fn local_time(now: &Zoned, at: i64) -> io::Result<Zoned> {
    Ok(Timestamp::from_millisecond(at)
        .map_err(|_| invalid_time())?
        .to_zoned(now.time_zone().clone()))
}

fn label(now: &Zoned, at: i64) -> io::Result<String> {
    let time = local_time(now, at)?;
    let format = if time.year() == now.year() {
        "%a, %d %b · %H:%M"
    } else {
        "%d %b %Y · %H:%M"
    };
    Ok(time.strftime(format).to_string())
}

fn choices(now: &Zoned) -> io::Result<Value> {
    let mut items = Vec::new();
    let mut add = |title: &str, at: i64| -> io::Result<()> {
        items.push(json!({"label":title, "at":at, "when":label(now,at)?}));
        Ok(())
    };
    let ms = now.timestamp().as_millisecond();
    let at = |days: usize, hour: i8| {
        std::iter::successors(Some(now.date()), |date| date.tomorrow().ok())
            .nth(days)
            .and_then(|date| date.at(hour, 0, 0, 0).to_zoned(now.time_zone().clone()).ok())
            .map(|time| time.timestamp().as_millisecond())
            .ok_or_else(invalid_time)
    };
    add("In three hours", ms + 3 * HOUR)?;
    if now.hour() < 17 {
        add("This evening", at(0, 19)?)?;
    }
    let tomorrow = at(1, 9)?;
    add("Tomorrow morning", tomorrow)?;
    let monday = 8 - usize::try_from(now.date().weekday().to_monday_one_offset()).map_err(|_| invalid_time())?;
    add("Next Monday", at(monday, 9)?)?;
    let custom = local_time(now, tomorrow)?.strftime("%Y-%m-%d %H:%M").to_string();
    Ok(json!({"ok":true,"choices":items,"custom":custom}))
}

fn deadline(now: &Zoned, p: &Value) -> io::Result<i64> {
    let at = if let Some(raw) = p["custom"].as_str() {
        let local = DateTime::strptime("%Y-%m-%d %H:%M", raw).map_err(|_| invalid_time())?;
        let time = local.to_zoned(now.time_zone().clone()).map_err(|_| invalid_time())?;
        if time.datetime() != local {
            return Err(error(
                "That local time is skipped when clocks change. Choose another time.",
            ));
        }
        time.timestamp().as_millisecond()
    } else {
        p["at"].as_i64().ok_or_else(invalid_time)?
    };
    let start = now.timestamp().as_millisecond();
    if at <= start || at > start + 732 * 24 * HOUR {
        return Err(invalid_time());
    }
    Ok(at)
}

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Reminder {
    id: String,
    revision: String,
    url: String,
    title: String,
    space: String,
    at: i64,
}

impl Reminder {
    fn new(p: &Value, at: i64) -> io::Result<Self> {
        let refused = || error("Choose a regular web tab without sign-in, payment or private details.");
        let address = p["url"].as_str().ok_or_else(refused)?;
        let title = p["title"].as_str().unwrap_or_default();
        let space = p["space"].as_str().unwrap_or_default();
        if p["private"] != false || p["safe"] != true || !(space.is_empty() || valid_key(space)) {
            return Err(refused());
        }
        page_context::may_share(address, title).map_err(|_| refused())?;
        let url = page_context::restorable(address).ok_or_else(refused)?.to_string();
        let clean = title.split_whitespace().collect::<Vec<_>>().join(" ");
        let title = clean.chars().filter(|c| !c.is_control()).take(300).collect();
        Ok(Self {
            id: key(),
            revision: key(),
            url,
            title,
            space: space.to_owned(),
            at,
        })
    }

    fn valid(&self) -> bool {
        valid_key(&self.id)
            && valid_key(&self.revision)
            && (self.space.is_empty() || valid_key(&self.space))
            && self.title.chars().count() <= 300
            && !self.title.chars().any(char::is_control)
            && self.at > 0
            && Timestamp::from_millisecond(self.at).is_ok()
            && page_context::may_share(&self.url, &self.title).is_ok()
            && page_context::restorable(&self.url).is_some_and(|url| url.as_str() == self.url)
    }

    fn matches(&self, p: &Value) -> bool {
        p["id"] == self.id && p["revision"] == self.revision
    }

    fn view(&self, now: &Zoned, delivery: bool) -> io::Result<Value> {
        let mut item = json!({"title":self.title,"id":self.id,"revision":self.revision,"at":self.at});
        if delivery {
            item["url"] = json!(self.url);
            item["space"] = json!(self.space);
        } else {
            let url = page_context::restorable(&self.url).ok_or_else(damaged)?;
            item["site"] = json!(url.host_str());
            item["when"] = json!(label(now, self.at)?);
        }
        Ok(item)
    }
}

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Queue {
    version: u8,
    items: Vec<Reminder>,
}

impl Queue {
    fn read(store: &Store) -> io::Result<Self> {
        let Some(bytes) = read_bytes(store, FILE, BYTES).map_err(|_| damaged())? else {
            return Ok(Self {
                version: 1,
                items: vec![],
            });
        };
        let mut queue: Self = serde_json::from_slice(&bytes).map_err(|_| damaged())?;
        let mut ids = HashSet::new();
        let mut destinations = HashSet::new();
        if queue.version != 1
            || queue.items.len() > MAX
            || queue
                .items
                .iter()
                .any(|item| !item.valid() || !ids.insert(&item.id) || !destinations.insert((&item.url, &item.space)))
        {
            return Err(damaged());
        }
        queue.items.sort_by_key(|item| item.at);
        Ok(queue)
    }

    fn save(&mut self, store: &Store) -> io::Result<()> {
        self.items.sort_by_key(|item| item.at);
        let full = || error("The snoozed tab list is full. Remove a reminder before adding another.");
        if self.items.len() > MAX {
            return Err(full());
        }
        let bytes = serde_json::to_vec(self)?;
        if bytes.len() > BYTES {
            return Err(full());
        }
        store
            .write_bytes_no_backup(FILE, &bytes)
            .map_err(|_| error("Couldn’t save snoozed tabs. No tabs were closed."))
    }

    fn delay(&self, ms: i64) -> Option<i64> {
        self.items
            .first()
            .map(|item| item.at.saturating_sub(ms).clamp(0, i64::from(i32::MAX) - 1000))
    }
}

fn call(store: &Store, method: &str, p: &Value, now: &Zoned) -> io::Result<Value> {
    let ms = now.timestamp().as_millisecond();
    if method == "choices" {
        return choices(now);
    }
    if method == "time" {
        return Ok(json!({"ok":true,"at":deadline(now,p)?}));
    }
    let mut queue = Queue::read(store)?;
    match method {
        "due" | "list" => {
            let due = method == "due";
            let items = queue
                .items
                .iter()
                .take_while(|item| !due || item.at <= ms)
                .take(if due { 20 } else { MAX })
                .map(|item| item.view(now, due))
                .collect::<io::Result<Vec<_>>>()?;
            return Ok(json!({"ok":true,"items":items,"delay":queue.delay(ms)}));
        }
        "now" => {
            let item = queue.items.iter().find(|item| item.matches(p)).ok_or_else(expired)?;
            return Ok(json!({"ok":true,"item":item.view(now,true)?}));
        }
        "add" => {
            let new = Reminder::new(p, deadline(now, p)?)?;
            if queue
                .items
                .iter()
                .any(|item| item.url == new.url && item.space == new.space)
            {
                return Err(error("Already snoozed. Use Snoozed tabs to change its time."));
            }
            if !new.valid() {
                return Err(error("This tab cannot be reopened safely."));
            }
            let mut answer = new.view(now, false)?;
            queue.items.push(new);
            queue.save(store)?;
            answer["ok"] = json!(true);
            answer["delay"] = json!(queue.delay(ms));
            return Ok(answer);
        }
        "change" => {
            let item = queue
                .items
                .iter_mut()
                .find(|item| item.matches(p))
                .ok_or_else(expired)?;
            item.at = deadline(now, p)?;
            item.revision = key();
        }
        "remove" => {
            let index = queue
                .items
                .iter()
                .position(|item| item.matches(p))
                .ok_or_else(expired)?;
            queue.items.remove(index);
        }
        "delivered" => {
            let receipts = p["items"]
                .as_array()
                .filter(|v| !v.is_empty() && v.len() <= 20)
                .ok_or_else(expired)?;
            let previous = queue.items.len();
            queue
                .items
                .retain(|item| !receipts.iter().any(|receipt| item.matches(receipt)));
            if queue.items.len() == previous {
                return Err(expired());
            }
        }
        _ => return Err(expired()),
    }
    queue.save(store)?;
    Ok(json!({"ok":true,"delay":queue.delay(ms)}))
}

pub(super) fn answer(store: &Store, method: &str, data: &str) -> Value {
    let result = (|| {
        let p: Value = (data.len() <= 64 * 1024)
            .then(|| serde_json::from_str(data).ok())
            .flatten()
            .ok_or_else(expired)?;
        call(store, method, &p, &Zoned::now())
    })();
    result.unwrap_or_else(|e| json!({"ok":false,"error":e.to_string()}))
}
