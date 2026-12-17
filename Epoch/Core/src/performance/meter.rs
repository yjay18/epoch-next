/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::collections::VecDeque;

const CLASSES: [&str; 5] = ["Web pages", "Browser", "Graphics", "Media", "Network"];
const POINTS: usize = 30;

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Process {
    id: u64,
    kind: usize,
    bytes: u64,
    cpu: f64,
    #[serde(default)]
    shared: bool,
    #[serde(default)]
    views: Vec<u64>,
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Sample {
    pub(super) processes: Vec<Process>,
    #[serde(default)]
    pub(super) choices: Vec<QuietTab>,
    #[serde(default)]
    capacity: u64,
    #[serde(default)]
    loaded: u32,
    #[serde(default)]
    asleep: u32,
}

#[derive(Default)]
struct Slice {
    bytes: u64,
    cpu: f64,
    count: usize,
}

pub(super) struct Page {
    pub(super) bytes: u64,
    pub(super) exclusive: bool,
}

#[derive(Default)]
pub(super) struct Inventory {
    pub(super) memory: u64,
    pub(super) pages: HashMap<u64, Page>,
    buckets: [Slice; CLASSES.len()],
    cpu: f64,
}

impl Inventory {
    pub(super) fn measure(processes: &[Process]) -> io::Result<Self> {
        if processes.is_empty() || processes.len() > 4096 {
            return Err(invalid());
        }
        let mut inventory = Self::default();
        let mut identities = HashSet::new();
        for process in processes {
            if !identities.insert(process.id)
                || !process.cpu.is_finite()
                || !(0.0..=100_000.0).contains(&process.cpu)
                || process.views.len() > 2048
                || (!process.views.is_empty() && process.kind != 0)
            {
                return Err(invalid());
            }
            inventory.memory = inventory.memory.checked_add(process.bytes).ok_or_else(invalid)?;
            inventory.cpu += process.cpu;
            let group = inventory.buckets.get_mut(process.kind).ok_or_else(invalid)?;
            group.bytes += process.bytes;
            group.cpu += process.cpu;
            group.count += 1;
            for &view in &process.views {
                let page = Page {
                    exclusive: !process.shared && process.views.len() == 1,
                    bytes: process.bytes,
                };
                if view == 0 || inventory.pages.insert(view, page).is_some() {
                    return Err(invalid());
                }
            }
        }
        Ok(inventory)
    }
}

pub(super) fn size(bytes: u64) -> String {
    if bytes >= 1024 * MIB {
        let gib = bytes as f64 / (1024 * MIB) as f64;
        if bytes.is_multiple_of(1024 * MIB) {
            format!("{gib:.0} GiB")
        } else {
            format!("{gib:.1} GiB")
        }
    } else if (1..MIB).contains(&bytes) {
        "<1 MiB".into()
    } else {
        format!("{} MiB", bytes / MIB)
    }
}

fn cpu(value: f64) -> String {
    if value >= 10.0 {
        format!("{value:.0}%")
    } else {
        format!("{value:.1}%")
    }
}

fn ratio(bytes: u64, denominator: u64) -> f64 {
    if denominator == 0 {
        0.0
    } else {
        (bytes as f64 / denominator as f64).min(1.0)
    }
}

#[derive(Default)]
pub(super) struct Display {
    history: VecDeque<(u64, f64)>,
    last: Option<Instant>,
}

impl Display {
    pub(super) fn frame(&mut self, now: Instant, inventory: &Inventory, sample: &Sample, goal: u32) -> Value {
        if self
            .last
            .is_none_or(|t| now.saturating_duration_since(t) > Duration::from_secs(8))
        {
            self.history.clear();
        }
        let ready = !self.history.is_empty();
        self.last = Some(now);
        if self.history.len() >= POINTS {
            self.history.pop_front();
        }
        self.history.push_back((inventory.memory, inventory.cpu));
        let target = u64::from(goal) * MIB;
        let over = target > 0 && inventory.memory > target;
        let scale = if target > 0 { target } else { sample.capacity };
        let peak = self.history.iter().map(|(bytes, _)| *bytes).max().unwrap_or_default();
        let cpu_peak = self.history.iter().map(|(_, cpu)| *cpu).fold(1.0, f64::max);
        let history: Vec<_> = self
            .history
            .iter()
            .map(|(b, c)| json!([ratio(*b, peak), c / cpu_peak]))
            .collect();
        let scale_label = if target > 0 {
            format!("{} target", size(target))
        } else if sample.capacity > 0 {
            format!("{} installed", size(sample.capacity))
        } else {
            "Physical memory".into()
        };
        let mut order = std::array::from_fn::<_, 5, _>(|i| i);
        order.sort_by_key(|&i| std::cmp::Reverse(inventory.buckets[i].bytes));
        let buckets:Vec<_>=order.iter().map(|&kind|{
            let part=&inventory.buckets[kind];
            json!({"name":CLASSES[kind],"count":part.count,"memory":size(part.bytes),"ratio":ratio(part.bytes,inventory.memory),
                "cpu":if ready {cpu(part.cpu)} else {"…".into()}})
        }).collect();
        json!({"ok":true,"memory":size(inventory.memory),"memoryRatio":ratio(inventory.memory,scale),"scale":scale_label,"over":over,
            "cpu":if ready {cpu(inventory.cpu)} else {"…".into()},"cpuRatio":if ready{(inventory.cpu/100.0).min(1.0)}else{0.0},
            "loaded":sample.loaded,"asleep":sample.asleep,"count":sample.processes.len(),"history":history,"buckets":buckets})
    }
}
