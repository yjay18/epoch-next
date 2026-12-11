/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Per-profile spending limits. Never guess a provider price. The charge is an estimate based
//! on the rates the user confirms. Unfinished requests keep their reservation until UTC midnight.

use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;

const MILLION: u64 = 1_000_000;
pub(crate) const DAY_MS: u64 = 86_400_000;

fn invalid() -> io::Error {
    io::Error::other("Enter a nonnegative amount with up to six decimal places")
}

fn micros(input: &str) -> io::Result<u64> {
    let (whole, fraction) = input.trim().split_once('.').unwrap_or((input.trim(), ""));
    if whole.len() > 5
        || fraction.len() > 6
        || (whole.is_empty() && fraction.is_empty())
        || !whole.bytes().chain(fraction.bytes()).all(|b| b.is_ascii_digit())
    {
        return Err(invalid());
    }
    let whole = whole.parse::<u64>().unwrap_or(0);
    let tail = fraction.parse::<u64>().unwrap_or(0) * 10u64.pow(6 - fraction.len() as u32);
    let value = whole * MILLION + tail;
    if value > 10_000 * MILLION {
        return Err(invalid());
    }
    Ok(value)
}

#[derive(Clone, Copy, Serialize, Deserialize, Debug, Default, PartialEq)]
pub(crate) struct Rates {
    input: u64,
    output: u64,
}

impl Rates {
    pub fn from_fields(data: &Value) -> io::Result<Option<Self>> {
        let input = data["inputRate"].as_str().unwrap_or("").trim();
        let output = data["outputRate"].as_str().unwrap_or("").trim();
        if input.is_empty() && output.is_empty() {
            return Ok(None);
        }
        Ok(Some(Self {
            input: micros(input)?,
            output: micros(output)?,
        }))
    }

    fn price(&self, input: u64, output: u64) -> u64 {
        // Rates are millionths of a dollar per million tokens. Round once, up to a microdollar.
        self.input
            .saturating_mul(input)
            .saturating_add(self.output.saturating_mul(output))
            .div_ceil(MILLION)
    }
}

#[derive(Clone, Copy, Debug, Serialize, Deserialize)]
pub(crate) struct Limits {
    calls: u32,
    budget: u64,
}

impl Default for Limits {
    fn default() -> Self {
        Self { calls: 30, budget: 0 }
    }
}

impl Limits {
    pub fn from_fields(data: &Value) -> io::Result<Self> {
        let calls = data["dailyRequests"]
            .as_u64()
            .filter(|n| (1..=1000).contains(n))
            .ok_or_else(|| io::Error::other("Choose a daily limit between 1 and 1,000 requests"))?;
        let amount = data["dailyBudget"].as_str().unwrap_or("").trim();
        let budget = if amount.is_empty() { 0 } else { micros(amount)? };
        Ok(Self {
            calls: calls as u32,
            budget,
        })
    }

    pub fn needs_rates(self) -> bool {
        self.budget > 0
    }
}

#[derive(Clone, Debug)]
pub(crate) struct Reservation {
    day: u64,
    rates: Option<Rates>,
    amount: u64,
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
struct Totals {
    day: u64,
    requests: u32,
    replies: u32,
    input: u64,
    output: u64,
    spent: u64,
    held: u64,
    unpriced: u32,
    incomplete: u32,
}

#[derive(Clone, Debug, Default, Serialize, Deserialize)]
pub(crate) struct Ledger {
    days: Vec<Totals>,
}

impl Ledger {
    pub fn report(&self, now: u64) -> Value {
        let day = now / DAY_MS;
        let today = self.days.iter().find(|row| row.day == day).cloned().unwrap_or(Totals {
            day,
            ..Totals::default()
        });
        let mut month = Totals::default();
        for row in self.days.iter().filter(|row| row.day <= day && day - row.day < 30) {
            month.requests = month.requests.saturating_add(row.requests);
            month.replies = month.replies.saturating_add(row.replies);
            month.spent = month.spent.saturating_add(row.spent);
            month.held = month.held.saturating_add(row.held);
            month.unpriced = month.unpriced.saturating_add(row.unpriced);
            month.incomplete = month.incomplete.saturating_add(row.incomplete);
            month.input = month.input.saturating_add(row.input);
            month.output = month.output.saturating_add(row.output);
        }
        json!({"today":today,"month":month,"resets":(day+1)*DAY_MS})
    }

    pub fn reserve(
        &mut self,
        now: u64,
        limits: Limits,
        rates: Option<Rates>,
        payload_size: usize,
        output_limit: u32,
    ) -> io::Result<Reservation> {
        let day = now / DAY_MS;
        if self.days.iter().any(|row| row.day > day) {
            return Err(io::Error::other("Check the system date before sending"));
        }
        self.days.retain(|row| day - row.day < 30);
        if self.days.last().is_none_or(|row| row.day != day) {
            self.days.push(Totals {
                day,
                ..Totals::default()
            });
        }
        let row = self.days.last_mut().unwrap();
        if row.requests >= limits.calls {
            return Err(io::Error::other("Daily request limit reached"));
        }
        // A byte per input token, plus room for provider message framing. Providers control
        // actual tokenization and billing, so this is a conservative local spending guard.
        let amount = rates.map_or(0, |price| price.price(payload_size as u64 + 256, output_limit.into()));
        if limits.budget > 0
            && (rates.is_none()
                || row.unpriced > 0
                || row.spent.saturating_add(row.held).saturating_add(amount) > limits.budget)
        {
            return Err(io::Error::other(
                "This request could exceed your daily budget. Check rates, past usage and reply length.",
            ));
        }
        row.requests += 1;
        row.held = row.held.saturating_add(amount);
        if rates.is_none() {
            row.unpriced = row.unpriced.saturating_add(1);
        }
        row.incomplete = row.incomplete.saturating_add(1);
        Ok(Reservation { day, rates, amount })
    }

    pub fn complete(&mut self, reservation: &Reservation, input: Option<u64>, output: Option<u64>) -> Option<u64> {
        let row = self.days.iter_mut().find(|row| row.day == reservation.day)?;
        row.replies = row.replies.saturating_add(1);
        row.input = row.input.saturating_add(input.unwrap_or(0));
        row.output = row.output.saturating_add(output.unwrap_or(0));
        let (Some(i), Some(o)) = (input, output) else {
            return None;
        };
        row.incomplete = row.incomplete.saturating_sub(1);
        row.held = row.held.saturating_sub(reservation.amount);
        let price = reservation.rates?.price(i, o);
        row.spent = row.spent.saturating_add(price);
        Some(price)
    }

    // Only for a known HTTP rejection, never for a timeout or interrupted stream.
    pub fn rejected(&mut self, reservation: &Reservation) {
        if let Some(row) = self.days.iter_mut().find(|row| row.day == reservation.day) {
            row.held = row.held.saturating_sub(reservation.amount);
            row.incomplete = row.incomplete.saturating_sub(1);
            if reservation.rates.is_none() {
                row.unpriced = row.unpriced.saturating_sub(1);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn exact_decimal_pricing_and_blocking_unpriced_sends() {
        assert_eq!(micros("0.00105").unwrap(), 1050);
        assert_eq!(micros(".5").unwrap(), 500_000);
        for amount in ["-3", "1.0000001", "NaN", "1e-3", "∞", "34.6.1", "10001"] {
            assert!(micros(amount).is_err());
        }
        let rates = Rates::from_fields(&json!({"inputRate":"1.75","outputRate":"6.50"}))
            .unwrap()
            .unwrap();
        assert_eq!(rates.price(1200, 300), 4050);
        let mut ledger = Ledger::default();
        let limit = Limits {
            calls: 2,
            budget: 10_000,
        };
        assert!(ledger.reserve(0, limit, None, 500, 500).is_err());
        let res = ledger.reserve(0, limit, Some(rates), 500, 600).unwrap();
        assert!(ledger.reserve(0, limit, Some(rates), 500, 600).is_err());
        assert_eq!(ledger.complete(&res, Some(1200), Some(300)), Some(4050));
        assert_eq!(ledger.report(0)["today"]["held"], 0);
        let second = ledger.reserve(0, limit, Some(rates), 500, 600).unwrap();
        ledger.rejected(&second);
        assert!(ledger.reserve(0, limit, Some(rates), 1, 1).is_err());
        assert_eq!(ledger.report(0)["today"]["requests"], 2);
        assert!(ledger.reserve(DAY_MS, limit, Some(rates), 1, 1).is_ok());
        assert_eq!(ledger.report(DAY_MS)["month"]["requests"], 3);
        assert!(ledger.reserve(0, limit, Some(rates), 1, 1).is_err());
    }

    #[test]
    fn an_interrupted_request_stays_reserved_across_a_restart() {
        let limits = Limits {
            calls: 10,
            budget: 1500,
        };
        let rates = Some(Rates {
            input: MILLION,
            output: MILLION,
        });
        let mut ledger = Ledger::default();
        let res = ledger.reserve(0, limits, rates, 600, 400).unwrap();
        assert_eq!(ledger.complete(&res, None, None), None);
        let mut loaded: Ledger = serde_json::from_slice(&serde_json::to_vec(&ledger).unwrap()).unwrap();
        assert!(loaded.reserve(0, limits, rates, 600, 400).is_err());
        assert_eq!(loaded.report(0)["today"]["held"], 1256);
        assert!(loaded.reserve(DAY_MS, limits, rates, 600, 400).is_ok());
    }
}
