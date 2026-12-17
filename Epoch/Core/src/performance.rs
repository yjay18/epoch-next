/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Profile resource readings and an opt-in soft memory target. Process
//! samples, display history and tab identities never go to disk. The native
//! tab/Hub checks run again before a proposed tab can actually be discarded.

mod meter;
#[cfg(test)]
mod tests;

use crate::storage::{Store, read_bytes};
use meter::{Inventory, Sample};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::{HashMap, HashSet};
use std::io;
use std::time::{Duration, Instant};

const FILE: &str = "performance.json";
const MIB: u64 = 1024 * 1024;
const GOALS: &[u32] = &[
    0, 512, 1024, 1536, 2048, 3072, 4096, 6144, 8192, 12288, 16384, 24576, 32768, 49152, 65536,
];
const MINUTES: &[u32] = &[0, 5, 10, 15, 30, 45, 60, 120, 240, 480, 1440];
const PERIOD: Duration = Duration::from_secs(30);
const PRESSURE: Duration = Duration::from_secs(60);
const COOL_DOWN: Duration = Duration::from_secs(60);

fn invalid() -> io::Error {
    io::Error::other("Performance data is unavailable. Try again.")
}

#[derive(Default, Deserialize, Serialize)]
#[serde(deny_unknown_fields)]
struct Settings {
    revision: u64,
    goal: u32,
}

impl Settings {
    fn load(store: &Store) -> io::Result<Self> {
        let Some(bytes) = read_bytes(store, FILE, 1024)? else {
            return Ok(Self::default());
        };
        let settings: Self = serde_json::from_slice(&bytes)?;
        if !GOALS.contains(&settings.goal) || settings.revision == 0 {
            return Err(invalid());
        }
        Ok(settings)
    }

    fn view(&self, idle: u32) -> Value {
        let limits = GOALS
            .iter()
            .map(|&v| {
                let label = if v == 0 {
                    "Off".into()
                } else {
                    meter::size(u64::from(v) * MIB)
                };
                json!({"value":v,"label":label})
            })
            .collect::<Vec<_>>();
        let mut times = MINUTES.to_vec();
        // Another Settings client may have saved a custom duration.
        if !times.contains(&idle) {
            times.push(idle);
            times.sort_unstable();
        }
        let choices = times
            .iter()
            .map(|&minutes| {
                let label = match minutes {
                    0 => "Never".into(),
                    60 => "1 hour".into(),
                    1440 => "1 day".into(),
                    n if n.is_multiple_of(60) => format!("{} hours", n / 60),
                    n => format!("{n} minutes"),
                };
                json!({"value":minutes,"label":label})
            })
            .collect::<Vec<_>>();
        json!({"ok":true,"revision":self.revision,"goal":self.goal,"idle":idle,"goals":limits,"intervals":choices,
            "delay":if self.goal>0 { PERIOD.as_millis() } else { 0 }})
    }
}

// A different renderer, document address or foreground visit clears the
// observation period, even when it happened between timer samples.
#[derive(Clone, Copy, Deserialize, Eq, PartialEq)]
#[serde(deny_unknown_fields)]
struct QuietTab {
    view: u64,
    visit: u64,
    navigation: u64,
}

#[derive(Default)]
struct Pressure {
    since: Option<Instant>,
    previous: Option<Instant>,
    attempt: Option<Instant>,
    observed: HashMap<u64, (QuietTab, Instant)>,
}

impl Pressure {
    fn tick(
        &mut self,
        now: Instant,
        inventory: &Inventory,
        goal: u32,
        choices: Vec<QuietTab>,
    ) -> io::Result<Option<u64>> {
        if goal == 0 || inventory.memory <= u64::from(goal) * MIB {
            *self = Self::default();
            return Ok(None);
        }
        if self
            .previous
            .is_some_and(|last| now.saturating_duration_since(last) > PERIOD + PERIOD / 2)
        {
            *self = Self::default();
        }
        self.previous = Some(now);
        let since = *self.since.get_or_insert(now);
        let mut current = HashMap::new();
        let mut best = None;
        for tab in choices {
            if tab.view == 0 || current.len() >= 2048 || current.contains_key(&tab.view) {
                return Err(invalid());
            }
            let Some(process) = inventory.pages.get(&tab.view) else {
                continue;
            };
            let first = self
                .observed
                .get(&tab.view)
                .filter(|(prior, _)| *prior == tab)
                .map_or(now, |(_, start)| *start);
            current.insert(tab.view, (tab, first));
            if now.saturating_duration_since(first) < PRESSURE {
                continue;
            }
            // Prefer a tab whose renderer does not serve another page. Within
            // that class prefer the largest footprint, then the oldest tab.
            let score = (
                process.exclusive,
                process.bytes,
                std::cmp::Reverse(tab.visit),
                std::cmp::Reverse(tab.view),
            );
            if best.is_none_or(|(prior, _)| score > prior) {
                best = Some((score, tab.view));
            }
        }
        self.observed = current;
        if now.saturating_duration_since(since) < PRESSURE
            || self
                .attempt
                .is_some_and(|t| now.saturating_duration_since(t) < COOL_DOWN)
        {
            return Ok(None);
        }
        if let Some((_, view)) = best {
            self.attempt = Some(now);
            self.observed.remove(&view);
            return Ok(Some(view));
        }
        Ok(None)
    }
}

#[derive(Default)]
pub(super) struct Monitor {
    settings: Option<Settings>,
    pressure: Pressure,
    display: meter::Display,
}

fn number(p: &Value, key: &str) -> io::Result<u32> {
    p[key].as_u64().and_then(|v| v.try_into().ok()).ok_or_else(invalid)
}

impl Monitor {
    fn config(&mut self, store: &Store) -> io::Result<&Settings> {
        if self.settings.is_none() {
            self.settings = Some(Settings::load(store)?);
        }
        self.settings.as_ref().ok_or_else(invalid)
    }

    fn request(&mut self, store: &Store, method: &str, data: &str, now: Instant) -> io::Result<Value> {
        if data.len() > 2 * 1024 * 1024 {
            return Err(invalid());
        }
        let goal = self.config(store)?.goal;
        match method {
            "read" => {
                let p: Value = serde_json::from_str(data)?;
                Ok(self.config(store)?.view(number(&p, "idle")?))
            }
            "save" => {
                let p: Value = serde_json::from_str(data)?;
                let prior = self.config(store)?;
                let next = number(&p, "goal")?;
                let idle = number(&p, "idle")?;
                if !GOALS.contains(&next) || !(MINUTES.contains(&idle) || p["currentIdle"] == idle) {
                    return Err(invalid());
                }
                if p["revision"] != prior.revision || p["currentIdle"] != p["initialIdle"] {
                    return Err(io::Error::other("Settings changed. Reopen Performance to review them."));
                }
                if next != prior.goal {
                    let settings = Settings {
                        revision: prior.revision.checked_add(1).ok_or_else(invalid)?,
                        goal: next,
                    };
                    store
                        .write_bytes_no_backup(FILE, &serde_json::to_vec(&settings)?)
                        .map_err(|_| io::Error::other("Couldn’t save the memory target."))?;
                    self.settings = Some(settings);
                    self.pressure = Pressure::default();
                }
                Ok(self.config(store)?.view(idle))
            }
            "sample" | "probe" | "tick" => {
                let sample: Sample = serde_json::from_str(data)?;
                let inventory = Inventory::measure(&sample.processes)?;
                if method == "sample" {
                    return Ok(self.display.frame(now, &inventory, &sample, goal));
                }
                if method == "probe" {
                    let high = goal > 0 && inventory.memory > u64::from(goal) * MIB;
                    if !high {
                        self.pressure = Pressure::default();
                    }
                    return Ok(json!({"ok":true,"high":high}));
                }
                let candidate = self.pressure.tick(now, &inventory, goal, sample.choices)?;
                Ok(json!({"ok":true,"candidate":candidate}))
            }
            "gap" => {
                self.pressure = Pressure::default();
                Ok(json!({"ok":true}))
            }
            "close" => {
                self.display = meter::Display::default();
                Ok(json!({"ok":true}))
            }
            _ => Err(invalid()),
        }
    }

    pub(super) fn answer(&mut self, store: &Store, method: &str, data: &str) -> String {
        self.request(store, method, data, Instant::now())
            .unwrap_or_else(|e| {
                if matches!(method, "tick" | "probe") {
                    self.pressure = Pressure::default();
                }
                let message = if matches!(e.kind(), io::ErrorKind::Other) {
                    e.to_string()
                } else {
                    invalid().to_string()
                };
                json!({"ok":false,"message":message})
            })
            .to_string()
    }
}
