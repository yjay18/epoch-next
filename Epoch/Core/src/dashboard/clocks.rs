/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Display clocks and meeting previews all project one instant. Only city
//! identifiers and explicitly saved deadlines are part of the dashboard.
//! No geolocation, network, per-city threads or background ticking.
use super::{id, invalid, text, valid_id};
use jiff::{
    Timestamp, Zoned,
    civil::{Date, DateTime},
    tz::{self, AmbiguousOffset, TimeZone},
};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;
use std::sync::LazyLock;

#[cfg(test)]
mod tests;

const LIMIT: usize = 5;
const EVENTS: usize = 6;
const MINUTE: i64 = 60_000;
const HALF_HOUR: i64 = 30 * MINUTE;

#[derive(Clone, Default, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Schedule {
    cities: Vec<String>,
    events: Vec<Deadline>,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Deadline {
    id: String,
    name: String,
    zone: String,
    start: i64,
    at: i64,
}

fn zone_name(key: &str) -> bool {
    key == "UTC"
        || (key.len() <= 80
            && key.contains('/')
            && !key.contains("//")
            && !key.starts_with('/')
            && !key.ends_with('/')
            && key
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'/' | b'-' | b'_' | b'+')))
}

fn city(key: &str) -> String {
    key.rsplit('/').next().unwrap_or(key).replace('_', " ")
}

const SUGGESTED: &[&str] = &[
    "Europe/London",
    "America/New_York",
    "Asia/Kolkata",
    "America/Los_Angeles",
    "Asia/Tokyo",
    "Europe/Paris",
    "Australia/Sydney",
    "Asia/Singapore",
    "UTC",
    "Asia/Dubai",
    "America/Toronto",
    "Pacific/Auckland",
];

struct ZoneName {
    id: String,
    name: String,
    terms: String,
    order: usize,
}

static CITIES: LazyLock<Vec<ZoneName>> = LazyLock::new(|| {
    let mut keys = tz::db()
        .available()
        .map(|name| name.to_string())
        .filter(|key| {
            zone_name(key)
                && matches!(
                    key.split('/').next(),
                    Some(
                        "Europe"
                            | "America"
                            | "Asia"
                            | "Africa"
                            | "Australia"
                            | "Pacific"
                            | "Indian"
                            | "Atlantic"
                            | "Antarctica"
                            | "Arctic"
                    )
                )
        })
        .collect::<Vec<_>>();
    keys.push("UTC".into());
    keys.sort();
    keys.dedup();
    keys.into_iter()
        .map(|id| {
            let name = city(&id);
            let aliases = match id.as_str() {
                "America/Los_Angeles" => "san francisco seattle california pacific time",
                "America/New_York" => "nyc boston washington eastern time",
                "Asia/Kolkata" => "india mumbai delhi bengaluru bangalore",
                "Europe/Dublin" => "ireland cork galway",
                "Europe/London" => "united kingdom uk manchester edinburgh",
                "Asia/Shanghai" => "china beijing",
                "Asia/Tokyo" => "japan osaka",
                "Australia/Sydney" => "australia canberra",
                "UTC" => "universal gmt",
                _ => "",
            };
            let terms = format!("{} {}", id.to_ascii_lowercase().replace(['_', '/'], " "), aliases);
            let order = SUGGESTED.iter().position(|v| *v == id).unwrap_or(100);
            ZoneName { id, name, terms, order }
        })
        .collect()
});

fn unknown() -> io::Error {
    invalid("Choose a city from the time zone list.")
}
fn out_of_range() -> io::Error {
    invalid("Choose a valid date and time.")
}
fn instant(at: i64) -> io::Result<Timestamp> {
    Timestamp::from_millisecond(at).map_err(|_| out_of_range())
}

fn resolve(id: &str) -> io::Result<TimeZone> {
    if id == "UTC" {
        return Ok(TimeZone::UTC);
    }
    if !zone_name(id) {
        return Err(unknown());
    }
    TimeZone::get(id).map_err(|_| unknown())
}

fn system(now: &Zoned) -> String {
    now.time_zone()
        .iana_name()
        .filter(|key| zone_name(key))
        .unwrap_or("UTC")
        .to_owned()
}

fn offset(time: &Zoned) -> String {
    let seconds = time.offset().seconds();
    if seconds == 0 {
        return "UTC".into();
    }
    let sign = if seconds < 0 { '−' } else { '+' };
    let minutes = seconds.unsigned_abs() / 60;
    if minutes.is_multiple_of(60) {
        format!("UTC{sign}{}", minutes / 60)
    } else {
        format!("UTC{sign}{}:{:02}", minutes / 60, minutes % 60)
    }
}

fn lookup(p: &Value, now: &Zoned) -> io::Result<Value> {
    let query = p["query"].as_str().unwrap_or("").trim();
    if query.len() > 96 || query.chars().any(char::is_control) {
        return Err(unknown());
    }
    let normalized = query.to_lowercase().replace(['_', '/'], " ");
    let mut matches = CITIES
        .iter()
        .filter(|row| normalized.split_whitespace().all(|part| row.terms.contains(part)))
        .collect::<Vec<_>>();
    matches.sort_unstable_by_key(|row| {
        let name = row.name.to_ascii_lowercase();
        (name != normalized, !name.starts_with(&normalized), row.order, name)
    });
    let items = matches
        .iter()
        .take(18)
        .filter_map(|row| {
            let time = now.timestamp().to_zoned(resolve(&row.id).ok()?);
            Some(
                json!({"zone":row.id,"name":row.name,"offset":offset(&time),"time":time.strftime("%H:%M").to_string()}),
            )
        })
        .collect::<Vec<_>>();
    Ok(json!({"ok":true,"items":items}))
}

// Resolve a user-entered wall time explicitly so a missed or repeated hour
// never silently shifts a meeting or changes a saved countdown.
fn wall_time(value: DateTime, zone: &TimeZone, later: bool) -> io::Result<(Zoned, bool)> {
    let occurrence = zone.to_ambiguous_zoned(value);
    let repeated = match occurrence.offset() {
        AmbiguousOffset::Gap { .. } => {
            return Err(invalid("That time is skipped when clocks change. Choose another time."));
        }
        AmbiguousOffset::Fold { .. } => true,
        _ => false,
    };
    let time = if later {
        occurrence.later()
    } else {
        occurrence.earlier()
    }
    .map_err(|_| out_of_range())?;
    Ok((time, repeated))
}

fn at_work(time: &Zoned) -> bool {
    time.date().weekday().to_monday_one_offset() <= 5 && (9..17).contains(&time.hour())
}

fn overlap(now: &Zoned, zones: &[TimeZone]) -> io::Result<Timestamp> {
    let ms = now.timestamp().as_millisecond();
    let first = ms - ms.rem_euclid(HALF_HOUR) + HALF_HOUR;
    for slot in 0..(8 * 48) {
        let start = instant(first + slot * HALF_HOUR)?;
        let end = instant(start.as_millisecond() + HALF_HOUR - 1)?;
        if zones
            .iter()
            .all(|zone| at_work(&start.to_zoned(zone.clone())) && at_work(&end.to_zoned(zone.clone())))
        {
            return Ok(start);
        }
    }
    Err(invalid(
        "No shared half-hour from 09:00 to 17:00 on weekdays in the next eight days. Try a time manually.",
    ))
}

fn clock(key: &str, time: &Zoned, local: Date, here: bool) -> Value {
    let date = time.date();
    let relative = if date == local {
        "Today".to_owned()
    } else if Some(date) == local.tomorrow().ok() {
        "Tomorrow".into()
    } else if Some(date) == local.yesterday().ok() {
        "Yesterday".into()
    } else {
        time.strftime("%a %d").to_string()
    };
    let hour = i32::from(time.hour());
    let minute = hour * 60 + i32::from(time.minute());
    let phase = match hour {
        6..=8 | 17..=19 => "dusk",
        9..=16 => "sun",
        _ => "moon",
    };
    json!({"zone":key,"name":city(key),"local":here,"date":time.strftime("%a, %d %b").to_string(),
           "time":time.strftime("%H:%M").to_string(),"offset":offset(time),"relative":relative,
           "minute":minute,"position":f64::from(minute)/14.4,"phase":phase,"office":at_work(time)})
}

impl Deadline {
    fn valid(&self) -> bool {
        valid_id(&self.id)
            && text(&self.name, 64)
            && zone_name(&self.zone)
            && self.start >= 0
            && self.start < self.at
            && self.at.saturating_sub(self.start) <= 3660 * 1440 * MINUTE
            && instant(self.at).is_ok()
    }
    fn view(&self, now: &Zoned) -> io::Result<Value> {
        let target = instant(self.at)?;
        let zone = resolve(&self.zone).unwrap_or(TimeZone::UTC);
        let date = target.to_zoned(zone.clone());
        let local = target.to_zoned(now.time_zone().clone());
        let left = (self.at - now.timestamp().as_millisecond()).max(0);
        let remaining = (left + MINUTE - 1) / MINUTE;
        let display = if remaining == 0 {
            "Reached".into()
        } else if remaining >= 1440 {
            format!("{}d {}h", remaining / 1440, remaining / 60 % 24)
        } else if remaining >= 60 {
            format!("{}h {:02}m", remaining / 60, remaining % 60)
        } else {
            format!("{remaining}m")
        };
        let progress = 1.0 - (left as f64 / (self.at - self.start) as f64).clamp(0.0, 1.0);
        let mut detail = date.strftime("%d %b %Y · %H:%M").to_string();
        let name = zone.iana_name().unwrap_or("UTC");
        if name != system(now) {
            detail.push_str(&format!(" · {}", city(name)));
        }
        let repeated = zone
            .to_ambiguous_zoned(date.datetime())
            .earlier()
            .is_ok_and(|first| first.timestamp() != target);
        Ok(
            json!({"event":self.id,"name":self.name,"display":display,"progress":100.0*progress,
           "past":left==0,"zone":name,"date":date.strftime("%Y-%m-%d").to_string(),
           "time":date.strftime("%H:%M").to_string(),"later":repeated,"detail":detail,
           "local":local.strftime("%a, %d %b %Y · %H:%M local time").to_string()}),
        )
    }
}

impl Schedule {
    pub(super) fn empty(&self) -> bool {
        self.cities.is_empty() && self.events.is_empty()
    }
    pub(super) fn valid(&self) -> bool {
        let mut seen = HashSet::new();
        self.cities.len() <= LIMIT
            && self.events.len() <= EVENTS
            && self.cities.iter().all(|key| zone_name(key) && seen.insert(key))
            && self.events.iter().all(|entry| entry.valid() && seen.insert(&entry.id))
    }
    fn frame(&self, p: &Value, now: &Zoned) -> io::Result<Value> {
        let local = system(now);
        let mut zones = vec![now.time_zone().clone()];
        let mut keys = vec![local.clone()];
        let mut pins = Vec::new();
        for name in &self.cities {
            let zone = resolve(name).ok();
            pins.push(json!({"zone":name,"name":city(name),"available":zone.is_some()}));
            if let Some(zone) = zone
                && name != &local
            {
                keys.push(name.clone());
                zones.push(zone);
            }
        }
        let mut days = Vec::new();
        for (i, date) in std::iter::successors(Some(now.date()), |d| d.tomorrow().ok())
            .take(9)
            .enumerate()
        {
            let caption = match i {
                0 => "Today".to_string(),
                1 => "Tomorrow".to_string(),
                _ => date.strftime("%a, %d %b").to_string(),
            };
            days.push(json!({"id":date.to_string(),"caption":caption}));
        }
        let later = p["later"] == true;
        let (reference, repeated, preview) = if p["overlap"] == true {
            if zones.len() < 2 {
                return Err(invalid("Add another city to find shared hours."));
            }
            (overlap(now, &zones)?.to_zoned(zones[0].clone()), false, true)
        } else if !p["minute"].is_null() || !p["day"].is_null() {
            let minute = p["minute"]
                .as_i64()
                .filter(|v| (0..1440).contains(v))
                .ok_or_else(out_of_range)?;
            let day: Date = p["day"]
                .as_str()
                .filter(|key| days.iter().any(|d| d["id"] == *key))
                .and_then(|s| s.parse().ok())
                .ok_or_else(out_of_range)?;
            let (time, repeated) = wall_time(day.at((minute / 60) as i8, (minute % 60) as i8, 0, 0), &zones[0], later)?;
            (time, repeated, true)
        } else {
            (now.clone(), false, false)
        };
        let rows = zones
            .iter()
            .enumerate()
            .map(|(i, zone)| {
                let time = reference.timestamp().to_zoned(zone.clone());
                clock(&keys[i], &time, reference.date(), i == 0)
            })
            .collect::<Vec<_>>();
        let mut events = self.events.iter().collect::<Vec<_>>();
        let ms = now.timestamp().as_millisecond();
        events.sort_by_key(|event| (event.at <= ms, if event.at > ms { event.at } else { -event.at }));
        let cards = events
            .into_iter()
            .map(|e| e.view(now))
            .collect::<io::Result<Vec<_>>>()?;
        let title = if rows.len() == 1 {
            "Add cities to compare their local times.".into()
        } else if rows.iter().all(|row| row["office"] == true) {
            "Within 09:00–17:00 in all cities.".into()
        } else {
            let in_hours = rows.iter().filter(|row| row["office"] == true).count();
            format!("{} of {} cities within weekday hours.", in_hours, rows.len())
        };
        let minute = i32::from(reference.hour()) * 60 + i32::from(reference.minute());
        Ok(
            json!({"ok":true,"rows":rows,"pins":pins,"days":days,"day":reference.date().to_string(),
             "minute":minute,"time":reference.strftime("%H:%M").to_string(),"later":later,"repeated":repeated,
             "preview":preview,"future":reference.timestamp()>now.timestamp(),"office":title,"events":cards,"max":LIMIT,"eventLimit":EVENTS,
             "local":local,"zone":city(&local),"delay":MINUTE-ms.rem_euclid(MINUTE)+35}),
        )
    }

    pub(super) fn read(&self, method: &str, p: &Value, ms: u64) -> io::Result<Value> {
        let now = instant(i64::try_from(ms).map_err(|_| out_of_range())?)?.to_zoned(TimeZone::system());
        match method {
            "clockRead" => self.frame(p, &now),
            "clockZones" => lookup(p, &now),
            _ => Err(unknown()),
        }
    }

    fn set_event(&mut self, p: &Value, now: &Zoned) -> io::Result<()> {
        let name = p["name"]
            .as_str()
            .map(str::trim)
            .filter(|s| text(s, 64))
            .ok_or_else(|| invalid("Give this countdown a name of up to 64 characters."))?;
        let zone = p["zone"].as_str().ok_or_else(unknown)?;
        let editing = if p["event"].is_null() {
            None
        } else {
            Some(
                self.events
                    .iter()
                    .position(|event| p["event"] == event.id)
                    .ok_or_else(|| invalid("This countdown was removed."))?,
            )
        };
        if !self.cities.iter().any(|id| id == zone)
            && system(now) != zone
            && editing.is_none_or(|i| self.events[i].zone != zone)
        {
            return Err(invalid("Add that city to World clocks first."));
        }
        let date = p["date"].as_str().ok_or_else(out_of_range)?;
        let time = p["time"].as_str().ok_or_else(out_of_range)?;
        if date.len() != 10 || time.len() != 5 {
            return Err(out_of_range());
        }
        let local = DateTime::strptime("%Y-%m-%d %H:%M", format!("{date} {time}")).map_err(|_| out_of_range())?;
        let (when, _) = wall_time(local, &resolve(zone)?, p["later"] == true)?;
        let mut entry = Deadline {
            id: editing.map_or_else(id, |i| self.events[i].id.clone()),
            name: name.to_owned(),
            zone: zone.to_owned(),
            at: when.timestamp().as_millisecond(),
            start: now.timestamp().as_millisecond(),
        };
        if let Some(i) = editing
            && entry.at == self.events[i].at
        {
            entry.start = self.events[i].start;
        }
        if !entry.valid() {
            return Err(invalid("Choose a future time within the next ten years."));
        }
        if let Some(i) = editing {
            self.events[i] = entry;
        } else if self.events.len() < EVENTS {
            self.events.push(entry);
        } else {
            return Err(invalid("This board already has six countdowns."));
        }
        Ok(())
    }

    pub(super) fn change(&mut self, method: &str, p: &Value, ms: u64) -> io::Result<()> {
        match method {
            "clockSet" => {
                let entries = p["cities"]
                    .as_array()
                    .filter(|v| v.len() <= LIMIT)
                    .ok_or_else(|| invalid("Choose up to five cities."))?;
                let mut next = Vec::new();
                for entry in entries {
                    let selected = entry.as_str().ok_or_else(unknown)?;
                    if !CITIES.iter().any(|item| item.id == selected) || resolve(selected).is_err() {
                        return Err(unknown());
                    }
                    if next.iter().any(|key| key == selected) {
                        return Err(invalid("Choose each city once."));
                    }
                    next.push(selected.to_owned());
                }
                self.cities = next;
                Ok(())
            }
            "countSet" => self.set_event(
                p,
                &instant(i64::try_from(ms).map_err(|_| out_of_range())?)?.to_zoned(TimeZone::system()),
            ),
            "countRemove" => {
                let index = self
                    .events
                    .iter()
                    .position(|e| p["event"] == e.id)
                    .ok_or_else(|| invalid("This countdown was removed."))?;
                self.events.remove(index);
                Ok(())
            }
            _ => Err(unknown()),
        }
    }
}
