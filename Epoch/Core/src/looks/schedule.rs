/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Local civil time, including overnight, repeated and skipped hours. Work
//! from the current instant on every wake rather than adding 24 hours.
use super::{Book, Mode, bad};
use jiff::Zoned;
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;

const MINUTE: i64 = 60_000;
const DAY: i64 = 1440 * MINUTE;
pub(super) const LIMIT: usize = 8;

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(deny_unknown_fields)]
struct Step {
    at: String,
    scheme: Mode,
    // None follows the selected look, even if the user later changes it.
    look: Option<String>,
}

#[derive(Clone, Debug, Serialize, Deserialize, PartialEq, Eq)]
#[serde(transparent)]
pub(super) struct Schedule(Vec<Step>);

impl Default for Schedule {
    fn default() -> Self {
        Self(vec![
            Step {
                at: "07:00".into(),
                scheme: Mode::Light,
                look: None,
            },
            Step {
                at: "19:00".into(),
                scheme: Mode::Dark,
                look: None,
            },
        ])
    }
}

pub(super) struct Active<'a> {
    pub(super) key: Option<&'a str>,
    pub(super) mode: Mode,
    pub(super) wake: Option<i64>,
    index: usize,
    next: usize,
}

impl Active<'_> {
    pub(super) fn display(&self) -> Value {
        json!({"index":self.index,"next":self.next,"scheme":self.mode,"wake":self.wake})
    }
}

fn minute(raw: &str) -> io::Result<i64> {
    let invalid = || bad("Use a local time from 00:00 to 23:59");
    let [a, b, b':', c, d] = *raw.as_bytes() else {
        return Err(invalid());
    };
    if ![a, b, c, d].iter().all(u8::is_ascii_digit) {
        return Err(invalid());
    }
    let hour = (a - b'0') * 10 + b - b'0';
    let part = (c - b'0') * 10 + d - b'0';
    if hour > 23 || part > 59 {
        return Err(invalid());
    }
    Ok(i64::from(hour) * 60 + i64::from(part))
}

impl Schedule {
    pub(super) fn read(book: &Book, raw: &Value) -> io::Result<Self> {
        let value: Self = serde_json::from_value(raw.clone()).map_err(|_| bad("Check the times in your schedule"))?;
        value.validate(book)?;
        Ok(value)
    }

    pub(super) fn validate(&self, book: &Book) -> io::Result<()> {
        if !(1..=LIMIT).contains(&self.0.len()) {
            return Err(bad("Set one to eight times"));
        }
        let mut times = Vec::with_capacity(self.0.len());
        for step in &self.0 {
            let at = minute(&step.at)?;
            if times.contains(&at) {
                return Err(bad("Choose a different time for each change"));
            }
            times.push(at);
            if !matches!(step.scheme, Mode::Light | Mode::Dark) {
                return Err(bad("Choose Light or Dark for each time"));
            }
            if let Some(key) = &step.look {
                book.look(key)?;
            }
        }
        Ok(())
    }

    pub(super) fn forget(&mut self, key: &str) {
        for step in &mut self.0 {
            if step.look.as_deref() == Some(key) {
                step.look = None;
            }
        }
    }

    pub(super) fn at(&self, now: &Zoned) -> io::Result<Active<'_>> {
        let instant = now.timestamp();
        let local = (instant.as_millisecond() + i64::from(now.offset().seconds()) * 1000).rem_euclid(DAY);
        let mut elapsed = DAY;
        let mut delay = DAY;
        let (mut index, mut next) = (0, 0);
        for (i, step) in self.0.iter().enumerate() {
            let start = minute(&step.at)? * MINUTE;
            // Exactly on a boundary, the new rule applies now. Its next
            // occurrence cannot be the next wake while other rules exist.
            let ago = (local - start).rem_euclid(DAY);
            if ago < elapsed {
                (index, elapsed) = (i, ago);
            }
            if DAY - ago < delay {
                (next, delay) = (i, DAY - ago);
            }
        }
        let step = self.0.get(index).ok_or_else(|| bad("Choose a time"))?;
        if self.0.len() > 1 {
            // Re-evaluate the civil clock at an intervening timezone
            // transition. If no rule changes there, simply rearm the timer.
            if let Some(change) = now.time_zone().following(instant).next() {
                let left = change.timestamp().as_millisecond() - instant.as_millisecond();
                delay = delay.min(left.max(1));
            }
        }
        Ok(Active {
            key: step.look.as_deref(),
            mode: step.scheme,
            wake: (self.0.len() > 1).then_some(delay),
            index,
            next,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn plan(raw: Value) -> Schedule {
        Schedule::read(&Book::default(), &raw).unwrap()
    }

    #[test]
    fn finds_previous_and_next_without_reordering_the_editor() {
        let schedule = plan(json!([
            {"at":"18:00","scheme":"dark","look":"ink"},
            {"at":"12:30","scheme":"light","look":"instrument"},
            {"at":"06:00","scheme":"light"}
        ]));
        let check = |when: &str, index, next, mode, wake| {
            let v = schedule.at(&when.parse().unwrap()).unwrap();
            assert_eq!((v.index, v.next, v.mode, v.wake), (index, next, mode, Some(wake)));
        };
        check(
            "2026-02-13T23:59:59.821[Asia/Kathmandu]",
            0,
            2,
            Mode::Dark,
            360 * MINUTE + 179,
        );
        check("2026-02-14T05:59:59.999[Asia/Kathmandu]", 0, 2, Mode::Dark, 1);
        check("2026-02-14T06:00[Asia/Kathmandu]", 2, 1, Mode::Light, 390 * MINUTE);
        check("2026-02-14T12:30[Asia/Kathmandu]", 1, 0, Mode::Light, 330 * MINUTE);
        check("2026-02-14T17:59[Asia/Kathmandu]", 1, 0, Mode::Light, MINUTE);
        let constant = plan(json!([{"at":"06:37","scheme":"dark","look":"ink"}]));
        let active = constant
            .at(&"2026-02-08T06:37[Europe/Lisbon]".parse().unwrap())
            .unwrap();
        assert_eq!((active.key, active.mode, active.wake), (Some("ink"), Mode::Dark, None));
    }

    #[test]
    fn civil_gap_and_fold_recompute_the_correct_local_rule() {
        let schedule = plan(json!([
            {"at":"01:30","scheme":"light"},
            {"at":"19:00","scheme":"dark"}
        ]));
        let check = |when: &str, mode, minutes| {
            let v = schedule.at(&when.parse().unwrap()).unwrap();
            assert_eq!((v.mode, v.wake), (mode, Some(minutes * MINUTE)));
        };
        check("2026-03-29T00:50+00:00[Europe/Lisbon]", Mode::Dark, 10);
        check("2026-03-29T02:00+01:00[Europe/Lisbon]", Mode::Light, 17 * 60);
        check("2026-10-25T01:45+01:00[Europe/Lisbon]", Mode::Light, 15);
        check("2026-10-25T01:00+00:00[Europe/Lisbon]", Mode::Dark, 30);
        check("2026-10-25T01:30+00:00[Europe/Lisbon]", Mode::Light, 17 * 60 + 30);
    }

    #[test]
    fn rejects_ambiguous_or_malformed_steps() {
        let book = Book::default();
        for at in ["", "8:15", "01:01:00", "01:61", "24:00", "1a:00", "11：00", "07:00 "] {
            assert!(Schedule::read(&book, &json!([{"at":at,"scheme":"light"}])).is_err());
        }
        for steps in [
            json!([]),
            json!([{"at":"01:59","scheme":"schedule"}]),
            json!([{"at":"01:59","scheme":"light","look":"unknown"}]),
            json!([{"at":"01:59","scheme":"dark","extra":3}]),
            json!([{"at":"01:59","scheme":"dark"},{"at":"01:59","scheme":"light"}]),
            json!(
                (0..9)
                    .map(|i| json!({"at":format!("10:0{i}"),"scheme":"light"}))
                    .collect::<Vec<_>>()
            ),
        ] {
            assert!(Schedule::read(&book, &steps).is_err());
        }
    }
}
