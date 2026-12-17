/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Open-tab watches. Only browser UI may present a selection or supply
//! measurements. A dashboard knows the displayed values and opaque IDs,
//! never DOM keys, page fragments, authenticated URLs or renderer tickets.
use super::*;
use crate::{bar, page_context::sensitive_detail};
use measure::{Locator, reading};
use std::collections::{HashMap, VecDeque};
use std::time::{Duration, Instant};

pub(crate) mod measure;
mod schedule;
pub(super) use schedule::Checks;
#[cfg(test)]
mod sensitive {
    pub(super) use super::sensitive_detail;
}
#[cfg(test)]
#[path = "../../../Extractor/src/watch.rs"]
mod renderer;
#[cfg(test)]
mod tests;

pub(super) const MAX: usize = 16;
const PER_BOARD: usize = 6;
const SAMPLES: usize = 48;
const INTERVALS: [u16; 7] = [0, 5, 15, 30, 60, 360, 1440];

fn stale() -> io::Error {
    invalid("This watch changed. Open it again.")
}

fn location(page: &Value) -> io::Result<String> {
    let bad = || invalid("Choose a regular web page without sensitive fields");
    if page["private"] != false {
        return Err(bad());
    }
    let raw = page["url"].as_str().ok_or_else(bad)?;
    let title = page["title"].as_str().ok_or_else(bad)?;
    if raw.len() > 4096 || title.len() > 4096 {
        return Err(bad());
    }
    let checked = page_context::restorable(raw).ok_or_else(bad)?;
    if checked.as_str() != raw {
        return Err(bad());
    }
    page_context::may_share(raw, title)?;
    Ok(raw.to_owned())
}

fn host(address: &str) -> String {
    page_context::restorable(address)
        .and_then(|u| u.host_str().map(str::to_owned))
        .unwrap_or_default()
}

fn label(raw: &str) -> io::Result<String> {
    let name = raw.trim();
    if !text(name, 56) || sensitive_detail(name) {
        return Err(invalid("Use a short label without private details"));
    }
    Ok(name.into())
}

fn interval(p: &Value) -> io::Result<u16> {
    p["interval"]
        .as_u64()
        .and_then(|n| u16::try_from(n).ok())
        .filter(|n| INTERVALS.contains(n))
        .ok_or_else(|| invalid("Choose a check interval"))
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(tag = "kind", rename_all = "lowercase", deny_unknown_fields)]
enum Rule {
    Off,
    Change,
    Above { threshold: f64 },
    Below { threshold: f64 },
    Contains { text: String },
    Stops { text: String },
}

impl Rule {
    fn valid(&self, numeric: bool) -> bool {
        match self {
            Self::Above { threshold } | Self::Below { threshold } => {
                numeric && threshold.is_finite() && threshold.abs() <= 1e15
            }
            Self::Contains { text: s } | Self::Stops { text: s } => text(s, 80) && !sensitive_detail(s),
            _ => true,
        }
    }

    fn fires(&self, previous: &str, current: &str) -> bool {
        if previous == current {
            return false;
        }
        let crossing = |test: &dyn Fn(f64) -> bool| {
            reading(previous)
                .zip(reading(current))
                .is_some_and(|((_, prev), (_, now))| !test(prev) && test(now))
        };
        match self {
            Self::Off => false,
            Self::Change => true,
            Self::Above { threshold } => crossing(&|v| v > *threshold),
            Self::Below { threshold } => crossing(&|v| v < *threshold),
            Self::Contains { text } | Self::Stops { text } => {
                let word = text.to_lowercase();
                let before = previous.to_lowercase().contains(&word);
                let after = current.to_lowercase().contains(&word);
                before != after && after == matches!(self, Self::Contains { .. })
            }
        }
    }
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Sample {
    at: u64,
    value: String,
}

#[derive(Clone, Copy, Serialize, Deserialize, PartialEq, Eq)]
#[serde(rename_all = "lowercase")]
enum Status {
    Ok,
    Closed,
    Multiple,
    Lost,
    Blocked,
}

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Watch {
    id: String,
    version: String,
    label: String,
    url: String,
    locator: Locator,
    interval: u16,
    paused: bool,
    rule: Rule,
    status: Status,
    attempted: u64,
    checked: u64,
    alert: Option<u64>,
    history: VecDeque<Sample>,
}

fn valid_reading(locator: &Locator, value: &str) -> bool {
    value.len() <= 320
        && !value.contains('@')
        && !sensitive_detail(value)
        && text(value, 240)
        && reading(value).map(|v| v.0) == locator.units
}

pub(super) fn valid_list(items: &[Watch]) -> bool {
    let mut ids = HashSet::new();
    items.len() <= PER_BOARD
        && items.iter().all(|w| {
            valid_id(&w.id)
                && ids.insert(&w.id)
                && valid_id(&w.version)
                && label(&w.label).is_ok_and(|s| s == w.label)
                && page_context::restorable(&w.url).is_some_and(|a| a.as_str() == w.url)
                && w.locator.valid()
                && w.rule.valid(w.locator.units.is_some())
                && INTERVALS.contains(&w.interval)
                && (1..=SAMPLES).contains(&w.history.len())
                && w.history.iter().all(|s| valid_reading(&w.locator, &s.value))
        })
}

fn delta(value: f64) -> String {
    let s = format!("{:.6}", value.abs());
    let digits = s.trim_end_matches('0').trim_end_matches('.');
    match (value, digits) {
        (0., _) => "0".into(),
        (_, "0") if value < 0. => "−<0.000001".into(),
        (_, "0") => "+<0.000001".into(),
        (n, _) if n < 0. => format!("−{digits}"),
        _ => format!("+{digits}"),
    }
}

fn spark(values: &[f64]) -> String {
    if values.len() < 2 {
        return String::new();
    }
    let lo = values.iter().copied().fold(f64::INFINITY, f64::min);
    let hi = values.iter().copied().fold(f64::NEG_INFINITY, f64::max);
    let points = values
        .iter()
        .enumerate()
        .map(|(i, v)| {
            let x = 4. + 212. * i as f64 / (values.len() - 1) as f64;
            let y = if lo < hi { 47. - 42. * (v - lo) / (hi - lo) } else { 26. };
            format!("{x:.1},{y:.1}")
        })
        .collect::<Vec<_>>();
    points.join(" ")
}

impl Watch {
    fn selected(p: &Value, now: u64) -> io::Result<Self> {
        let url = location(&p["page"])?;
        let name = label(p["label"].as_str().unwrap_or(&host(&url)))?;
        let locator: Locator = serde_json::from_value(p["reading"]["locator"].clone()).map_err(|_| stale())?;
        let value = p["reading"]["value"].as_str().ok_or_else(stale)?;
        if !locator.valid() || !valid_reading(&locator, value) {
            return Err(invalid("Pick a short, recognizable value without private details"));
        }
        Ok(Self {
            id: id(),
            version: id(),
            label: name,
            url,
            locator,
            interval: interval(p)?,
            paused: false,
            rule: Rule::Change,
            status: Status::Ok,
            attempted: now,
            checked: now,
            alert: None,
            history: VecDeque::from([Sample {
                at: now,
                value: value.into(),
            }]),
        })
    }

    fn settings(&mut self, p: &Value, now: u64) -> io::Result<()> {
        self.label = label(p["label"].as_str().unwrap_or_default())?;
        self.interval = interval(p)?;
        let rule: Rule = serde_json::from_value(p["rule"].clone()).map_err(|_| invalid("Check the alert condition"))?;
        if !rule.valid(self.locator.units.is_some()) {
            return Err(invalid("Choose a matching condition and enter a valid threshold"));
        }
        self.rule = rule;
        self.alert = None;
        self.attempted = now;
        Ok(())
    }

    fn update(&mut self, p: &Value, now: u64) {
        self.attempted = now;
        self.version = id();
        self.status = match p["failure"].as_str() {
            Some("closed") => Status::Closed,
            Some("multiple") => Status::Multiple,
            Some("blocked") => Status::Blocked,
            Some(_) => Status::Lost,
            None => {
                if location(&p["page"]).ok().as_ref() != Some(&self.url) {
                    self.status = Status::Blocked;
                    return;
                }
                let value = p["reading"]["value"].as_str().unwrap_or_default();
                if !valid_reading(&self.locator, value) {
                    self.status = Status::Lost;
                    return;
                }
                self.checked = now;
                let Some(last) = self.history.back() else { return };
                if value != last.value {
                    if self.rule.fires(&last.value, value) {
                        self.alert = Some(now);
                    }
                    if self.history.len() >= SAMPLES {
                        self.history.pop_front();
                    }
                    self.history.push_back(Sample {
                        at: now,
                        value: value.into(),
                    });
                }
                Status::Ok
            }
        };
    }

    pub(super) fn view(&self) -> Value {
        let Some(last) = self.history.back() else {
            return Value::Null;
        };
        let numbers = self
            .history
            .iter()
            .filter_map(|s| reading(&s.value).map(|v| v.1))
            .collect::<Vec<_>>();
        let difference = if numbers.len() > 1 {
            Some(delta(numbers[numbers.len() - 1] - numbers[numbers.len() - 2]))
        } else {
            None
        };
        let history: Vec<_> = self.history.iter().rev().collect();
        json!({"id":self.id,"version":self.version,"label":self.label,"host":host(&self.url),
            "value":last.value,"history":history,"numeric":self.locator.units.is_some(),"delta":difference,
            "points":spark(&numbers),"changed":last.at,"checked":self.checked,"attempted":self.attempted,"status":self.status,
            "alert":self.alert,"rule":self.rule,"paused":self.paused,"interval":self.interval,"intervals":INTERVALS})
    }
}
