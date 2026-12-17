/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Opt-in effects of a running timer. Only the native window coordinator
//! supplies tab hosts, receives a session ID or grants a break. No path,
//! query string, page text or browsing history is needed here.
use super::{Board, Catalog, Dashboards, Store, Timer, Widget, id, invalid, valid_id};
use jiff::{Timestamp, tz::TimeZone};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;

const LIMIT: usize = 100;
const BREAK: u64 = 5 * 60 * 1000;

#[derive(Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Rule {
    host: String,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    allow: Option<u64>,
}

#[derive(Default, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Plan {
    rules: Vec<Rule>,
    quiet: bool,
    panels: bool,
    session: Option<String>,
}

fn invalid_domain() -> io::Error {
    invalid("Use site names such as example.com, without paths or ports")
}

fn domain(input: &str) -> io::Result<String> {
    let s = input.strip_suffix('.').unwrap_or(input);
    if s.is_empty()
        || s.len() > 768
        || s.chars()
            .any(|c| c.is_control() || c.is_whitespace() || "/@?#%\\*".contains(c))
    {
        return Err(invalid_domain());
    }
    let parsed = url::Host::parse(s).map_err(|_| invalid_domain())?;
    if let url::Host::Domain(d) = &parsed
        && (d.len() > 253
            || !d.contains('.') && d != "localhost"
            || d.split('.').any(|l| {
                l.is_empty()
                    || l.len() > 63
                    || l.starts_with('-')
                    || l.ends_with('-')
                    || !l.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'-')
            }))
    {
        return Err(invalid_domain());
    }
    if matches!(parsed, url::Host::Ipv4(_)) && parsed.to_string() != s {
        return Err(invalid_domain());
    }
    Ok(parsed.to_string())
}

fn covers(parent: &str, host: &str) -> bool {
    parent == host || host.strip_suffix(parent).is_some_and(|s| s.ends_with('.'))
}

fn parse(s: &str) -> io::Result<Vec<Rule>> {
    if s.len() > 27000 {
        return Err(invalid("Keep up to 100 sites"));
    }
    let mut list: Vec<Rule> = Vec::new();
    for token in s.split([',', '\n', '\r']).map(str::trim).filter(|s| !s.is_empty()) {
        let host = domain(token)?;
        if list.iter().any(|rule| covers(&rule.host, &host)) {
            continue;
        }
        list.retain(|rule| !covers(&host, &rule.host));
        if list.len() >= LIMIT {
            return Err(invalid("Keep up to 100 sites"));
        }
        list.push(Rule { host, allow: None });
    }
    Ok(list)
}

fn time(ms: u64) -> String {
    Timestamp::from_millisecond(ms as i64)
        .ok()
        .map_or_else(String::new, |t| {
            t.to_zoned(TimeZone::system()).strftime("%H:%M").to_string()
        })
}

fn running(t: &Timer, now: u64) -> bool {
    t.until.is_some_and(|v| v > now)
}

impl Plan {
    pub(super) fn empty(&self) -> bool {
        self.rules.is_empty() && !self.quiet && !self.panels
    }
    pub(super) fn valid(&self, timer: &Timer) -> bool {
        self.rules.len() <= LIMIT
            && self
                .session
                .as_ref()
                .is_none_or(|s| valid_id(s) && timer.until.is_some())
            && self.rules.iter().enumerate().all(|(i, r)| {
                domain(&r.host).is_ok_and(|h| h == r.host)
                    && r.allow
                        .is_none_or(|v| self.session.is_some() && timer.until.is_some_and(|t| v <= t))
                    && !self.rules[..i]
                        .iter()
                        .any(|x| covers(&r.host, &x.host) || covers(&x.host, &r.host))
            })
    }

    pub(super) fn reset(&mut self, start: bool) {
        self.session = (start && !self.empty()).then(id);
        for rule in &mut self.rules {
            rule.allow = None;
        }
    }

    pub(super) fn summary(&self) -> Value {
        json!({"configured":!self.empty(),"count":self.rules.len(),"quiet":self.quiet,"panels":self.panels})
    }

    pub(super) fn settings(&self, timer: &Timer, now: u64) -> Value {
        let rules: Vec<_> = self.rules.iter().map(|r| &r.host).collect();
        json!({"ok":true,"sites":rules,"quiet":self.quiet,"panels":self.panels,
            "timer":timer.state(now),"until":timer.until.map(time)})
    }

    fn paused_site(&self, request: &Value, now: u64) -> io::Result<Option<&Rule>> {
        let host = domain(request["host"].as_str().ok_or_else(invalid_domain)?)?;
        Ok(self
            .rules
            .iter()
            .find(|r| covers(&r.host, &host) && r.allow.is_none_or(|v| v <= now)))
    }
}

impl Board {
    pub(super) fn configure_focus(&mut self, p: &Value, now: u64) -> io::Result<()> {
        if running(&self.timer, now) {
            return Err(invalid("Pause the timer before changing focus settings"));
        }
        let bad = || invalid("Check your focus settings");
        let minutes = p["minutes"]
            .as_u64()
            .filter(|n| (5..=240).contains(n))
            .ok_or_else(|| invalid("Choose between 5 and 240 minutes"))?;
        let plan = Plan {
            rules: parse(p["sites"].as_str().ok_or_else(bad)?)?,
            quiet: p["quiet"].as_bool().ok_or_else(bad)?,
            panels: p["panels"].as_bool().ok_or_else(bad)?,
            session: None,
        };
        if self.timer.minutes != minutes || self.timer.remaining(now) == 0 {
            self.change("timer", &json!({"command":"duration","minutes":minutes}), now)?;
        }
        self.plan = plan;
        if !self.widgets.contains(&Widget::Focus) {
            self.remember_layout();
            self.widgets.insert(0, Widget::Focus);
        }
        Ok(())
    }
}

impl Catalog {
    pub(super) fn current_focus(&self, now: u64) -> Option<usize> {
        // Older versions permitted independent timers. Prefer one with
        // effects when it exists and leave any plain deadlines intact.
        self.boards
            .iter()
            .enumerate()
            .filter(|(_, b)| running(&b.timer, now))
            .min_by_key(|(_, b)| b.plan.session.is_none())
            .map(|(i, _)| i)
    }
}

impl Dashboards {
    pub(super) fn native_focus(&mut self, store: &Store, method: &str, p: &Value, now: u64) -> io::Result<Value> {
        if p["private"] != false {
            return Err(invalid("Focus needs a regular window"));
        }
        let catalog = self.catalog(store)?;
        let index = catalog.current_focus(now);
        if method == "focusState" {
            let Some(i) = index else {
                return Ok(json!({"ok":true,"active":false,"id":"work"}));
            };
            let b = &catalog.boards[i];
            let end = b.timer.until.ok_or_else(|| invalid("Timer unavailable"))?;
            let next = b
                .plan
                .rules
                .iter()
                .filter_map(|r| r.allow)
                .filter(|&t| t > now)
                .min()
                .unwrap_or(end);
            return Ok(
                json!({"ok":true,"active":true,"id":b.id,"name":b.name,"until":time(end),
                "session":b.plan.session,"delay":(next-now).min(240*60000),
                "quiet":b.plan.quiet,"panels":b.plan.panels,"sites":!b.plan.rules.is_empty()}),
            );
        }
        let stale = || invalid("The focus session has changed");
        let i = index.ok_or_else(stale)?;
        let board = &catalog.boards[i];
        if board.plan.session.as_ref().is_none_or(|s| p["session"] != *s) {
            return Err(stale());
        }
        if method == "focusMatch" {
            let rule = board.plan.paused_site(p, now)?.map(|r| r.host.as_str());
            return Ok(json!({"ok":true,"rule":rule}));
        }
        let mut next = catalog.clone();
        let b = &mut next.boards[i];
        match method {
            "focusEnd" => b.change("timer", &json!({"command":"reset"}), now)?,
            "focusAllow" => {
                let rule = board
                    .plan
                    .paused_site(p, now)?
                    .filter(|r| p["rule"] == r.host)
                    .ok_or_else(stale)?;
                let target = b
                    .plan
                    .rules
                    .iter_mut()
                    .find(|r| r.host == rule.host)
                    .ok_or_else(stale)?;
                target.allow = Some(board.timer.until.ok_or_else(stale)?.min(now + BREAK));
            }
            _ => return Err(stale()),
        }
        b.revision = id();
        self.save(store, next, i, now)
    }
}

#[cfg(test)]
mod tests;
