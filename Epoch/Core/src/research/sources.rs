/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::{LIMIT, bad, fetchable, id, stale, terms};
use crate::{
    compare::{
        Candidate,
        passages::{self, Passage},
    },
    page_context,
    reading::Article,
};
use serde_json::{Value, json};
use std::io;
use url::Url;

#[derive(Clone)]
pub(super) struct Target {
    pub key: String,
    pub view: Option<u64>,
    pub title: String,
    pub host: String,
    pub url: String,
}

impl Target {
    pub fn tab(row: &Value) -> Option<Self> {
        let c = Candidate::new(row)?;
        (c.view != 0).then_some(Self {
            key: c.id,
            view: Some(c.view),
            title: c.title,
            host: c.host,
            url: c.url,
        })
    }
    pub fn link(url: Url, title: &str) -> Option<Self> {
        let host = url.domain()?.to_string();
        let title: String = title
            .split_whitespace()
            .collect::<Vec<_>>()
            .join(" ")
            .chars()
            .filter(|c| !c.is_control() && !matches!(*c, '\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'))
            .take(160)
            .collect();
        page_context::may_share(url.as_str(), &title).ok()?;
        Some(Self {
            key: id(),
            view: None,
            title,
            host,
            url: url.into(),
        })
    }

    pub fn card(&self) -> Value {
        let label = if self.title.trim().is_empty() {
            &self.host
        } else {
            &self.title
        };
        json!({"key":self.key,"title":label,"host":self.host,"url":self.url,
            "kind":if self.view.is_some() {"tab"} else {"link"}})
    }

    // Only the native adapter receives the view ID and per-read ticket.
    pub fn request(&self, ticket: &str) -> Value {
        json!({"ticket":ticket,"view":self.view,"url":self.url,"title":self.title})
    }

    pub fn matches(&self, p: &Value) -> bool {
        p["view"] == json!(self.view) && p["url"] == self.url && p["title"] == self.title
    }

    pub fn capture(&self, p: &Value, topic: &[String]) -> io::Result<Evidence> {
        if !self.matches(p) {
            return Err(stale());
        }
        let raw = p["capture"]
            .as_str()
            .filter(|s| s.len() <= 2 * 1024 * 1024)
            .ok_or_else(|| bad("No readable page"))?;
        let mut data: Value = serde_json::from_str(raw).map_err(|_| bad("Could not read the page"))?;
        if data.get("sensitive").and_then(Value::as_bool) != Some(false) {
            return Err(bad("Skipped a page with private fields or an incomplete check"));
        }
        let mut row = self.clone();
        let mut links = data
            .as_object_mut()
            .and_then(|o| o.remove("links"))
            .unwrap_or(Value::Null);
        let links = links.as_array_mut().map(std::mem::take).unwrap_or_default();
        if self.view.is_none() {
            if data.get("url").is_some() {
                return Err(stale());
            }
            // A fetched document cannot claim a different source or base.
            data["url"] = json!(self.url);
            if let Some(title) = data["title"].as_str().filter(|s| !s.trim().is_empty()) {
                row.title = title.chars().take(240).collect();
            }
        }
        page_context::may_share(&row.url, &row.title)?;
        let article = Article::from_extracted(&row.url, &row.title, data)?;
        let (_, mut body, partial) = article.context();
        if body.trim().is_empty() || article.sensitive {
            return Err(bad("No readable text in this source"));
        }
        let partial = partial || body.len() > 128 * 1024;
        body.truncate(body.floor_char_boundary(128 * 1024));
        let mut quotes = passages::extract(&row.url, &body, topic);
        let matched = !topic.is_empty() && !quotes.is_empty();
        if !matched {
            if quotes.is_empty() {
                quotes = passages::extract(&row.url, &body, &[]);
            }
            quotes.truncate(1);
        } else {
            quotes.truncate(3);
        }
        let mut proposed = vec![];
        if let Ok(base) = Url::parse(&row.url) {
            for link in links.into_iter().take(64) {
                let Some(url) = link[0]
                    .as_str()
                    .filter(|s| !s.starts_with('#') && s.len() <= 2048)
                    .and_then(|s| base.join(s).ok())
                    .and_then(|u| fetchable(u.as_str()))
                else {
                    continue;
                };
                let Some(label) = link[1].as_str().filter(|s| !s.trim().is_empty() && s.len() <= 700) else {
                    continue;
                };
                let Some(link) = Target::link(url, label) else { continue };
                if link.url == row.url || proposed.iter().any(|(_, t): &(usize, Target)| t.url == link.url) {
                    continue;
                }
                let words = terms(&format!("{} {}", link.title, link.url));
                let score =
                    words.iter().filter(|term| topic.contains(term)).count() * 2 + usize::from(link.host == row.host);
                proposed.push((score, link));
            }
        }
        proposed.sort_by_key(|(score, _)| std::cmp::Reverse(*score));
        proposed.truncate(LIMIT);
        Ok(Evidence {
            source: row,
            matched,
            quotes,
            partial,
            proposed,
        })
    }
}

pub(super) struct Evidence {
    pub source: Target,
    pub quotes: Vec<Passage>,
    pub matched: bool,
    pub partial: bool,
    pub proposed: Vec<(usize, Target)>,
}

impl Evidence {
    pub fn view(&self) -> Value {
        json!({"source":self.source.card(),"quotes":self.quotes,"matched":self.matched,"partial":self.partial})
    }
}
