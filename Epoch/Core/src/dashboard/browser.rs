/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Projections of the native browser stores. A page sees labels and opaque,
//! process-local keys. Opening a row requires a fresh native snapshot of the
//! same source and a second eligibility check. There is no second index.
use super::{Board, Widget, invalid};
use crate::page_context::{display_text, may_share, restorable, sensitive_detail};
use jiff::{Timestamp, Zoned, tz::TimeZone};
use serde_json::{Value, json};
use sha2::{Digest, Sha256};
use std::cmp::Reverse;
use std::collections::HashSet;
use std::io;
use std::sync::LazyLock;
use uuid::Uuid;

const TAKE: usize = 8;
static SALT: LazyLock<Uuid> = LazyLock::new(Uuid::new_v4);

fn unavailable() -> io::Error {
    invalid("Reopen the dashboard to refresh this list")
}

pub(super) fn permit(b: &Board, p: &Value) -> io::Result<Value> {
    let widget = match p["kind"].as_str() {
        Some("tabs") => Widget::Tabs,
        Some("bookmarks") => Widget::Bookmarks,
        Some("recent") => Widget::Recent,
        Some("downloads") => Widget::Downloads,
        Some("spend") => Widget::Spend,
        _ => return Err(unavailable()),
    };
    if !b.widgets.contains(&widget) {
        return Err(unavailable());
    }
    Ok(json!({"ok":true}))
}

fn size(n: u64) -> String {
    match n {
        0..=1023 => format!("{n} B"),
        1024..=1048575 => format!("{:.1} KB", n as f64 / 1024.0),
        1048576..=1073741823 => format!("{:.1} MB", n as f64 / 1048576.0),
        _ => format!("{:.1} GB", n as f64 / 1073741824.0),
    }
}

fn download(row: &Value) -> Option<Value> {
    if row["private"] != false {
        return None;
    }
    let name = row["name"].as_str()?;
    if name.is_empty() || name.len() > 1024 || name.contains(['\\', '/']) || sensitive_detail(name) {
        return None;
    }
    let done = row["received"].as_u64()?;
    let total = row["total"].as_u64().filter(|v| *v > 0);
    let status = row["status"].as_str()?;
    let active = matches!(status, "running" | "paused");
    let progress = total
        .filter(|_| active)
        .map(|total| (u128::from(done) * 100 / u128::from(total)).min(100) as u8);
    let detail = match status {
        "running" => progress.map_or_else(|| size(done), |n| format!("{n}%")),
        "paused" => "Paused".into(),
        "complete" => size(done),
        "failed" => "Failed".into(),
        "canceled" => "Canceled".into(),
        _ => return None,
    };
    Some(json!({"title":display_text(name,120),"detail":detail,"progress":progress,"active":active}))
}

fn key(kind: &str, identity: &str, address: &str) -> String {
    let mut hash = Sha256::new();
    hash.update(SALT.as_bytes());
    for text in [kind, identity, address] {
        hash.update((text.len() as u64).to_le_bytes());
        hash.update(text.as_bytes());
    }
    format!("{:x}", hash.finalize())
}

// A visit's local date and time stay correct as the board sits open. No
// minute timer or database query is needed just to age a relative label.
fn visit_time(at: Option<i64>, clock: Option<&Zoned>) -> String {
    let (Some(time), Some(clock)) = (at.and_then(|m| Timestamp::from_millisecond(m).ok()), clock) else {
        return String::new();
    };
    let then = time.to_zoned(clock.time_zone().clone());
    let format = if then.year() == clock.year() {
        "%d %b · %H:%M"
    } else {
        "%d %b %Y"
    };
    then.strftime(format).to_string()
}

pub(super) fn rows(p: &Value, now: u64) -> io::Result<Value> {
    let kind = p["kind"]
        .as_str()
        .filter(|k| matches!(*k, "recent" | "tabs" | "bookmarks" | "downloads"))
        .ok_or_else(unavailable)?;
    let input = p["rows"]
        .as_array()
        .filter(|a| a.len() <= 512)
        .ok_or_else(unavailable)?;
    let opening = p
        .get("key")
        .map(|v| {
            v.as_str()
                .filter(|s| s.len() == 64 && s.bytes().all(|b| b.is_ascii_hexdigit()))
                .ok_or_else(unavailable)
        })
        .transpose()?;
    if p["private"] != false || (opening.is_some() && kind == "downloads") {
        return Err(unavailable());
    }
    let clock = (kind == "recent")
        .then(|| {
            i64::try_from(now)
                .ok()
                .and_then(|ms| Timestamp::from_millisecond(ms).ok())
        })
        .flatten()
        .map(|t| t.to_zoned(TimeZone::system()));
    let mut candidates: Vec<_> = input.iter().enumerate().collect();
    candidates.sort_by_key(|(_, r)| {
        let live = kind == "downloads" && matches!(r["status"].as_str(), Some("running" | "paused"));
        (Reverse(live), Reverse(r["at"].as_u64().unwrap_or_default()))
    });
    let mut seen = HashSet::new();
    let mut items = Vec::new();
    for (index, r) in candidates {
        if items.len() == TAKE {
            break;
        }
        if kind == "downloads" {
            if let Some(item) = download(r) {
                items.push(item);
            }
            continue;
        }
        let Some(address) = r["address"].as_str().filter(|s| s.len() <= 4096) else {
            continue;
        };
        let Some(title) = r["title"].as_str().filter(|s| s.len() <= 2048) else {
            continue;
        };
        if r["private"] != false || may_share(address, title).is_err() {
            continue;
        }
        let Some(url) = restorable(address) else {
            continue;
        };
        let Some(host) = url.host_str() else {
            continue;
        };
        let Some(identity) = r["identity"].as_str().filter(|s| !s.is_empty() && s.len() <= 160) else {
            continue;
        };
        let token = key(kind, identity, address);
        if !seen.insert(if kind == "tabs" { token.as_str() } else { address }.to_owned()) {
            continue;
        }
        if opening == Some(token.as_str()) {
            return Ok(json!({"ok":true,"index":index}));
        }
        let host = host.strip_prefix("www.").unwrap_or(host);
        let mut title = display_text(title, 140);
        if title.is_empty() || title.contains("://") || title == address || sensitive_detail(&title) {
            title = host.to_owned();
        }
        let asleep = kind == "tabs" && r["asleep"] == true;
        let pin = kind == "tabs" && r["pinned"] == true;
        let detail = if kind == "recent" {
            visit_time(r["at"].as_i64(), clock.as_ref())
        } else if asleep {
            "Sleeping".into()
        } else if pin {
            "Pinned".into()
        } else if title == host {
            String::new()
        } else {
            host.to_owned()
        };
        items.push(json!({"title":title,"detail":detail,"host":host,"key":token,"asleep":asleep,"pinned":pin}));
    }
    if opening.is_some() {
        return Err(invalid("That item changed. Choose it again."));
    }
    Ok(json!({"ok":true,"items":items}))
}

#[cfg(test)]
mod tests;
