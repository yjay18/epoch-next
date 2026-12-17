/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Treat the rendered document as data. It supplies neither a task nor the
//! actions to run. The browser builds choices from a bounded typed snapshot.

use super::{Step, address, bad, clean, id, stale};
use crate::{
    chat::Chat,
    compare::{passages, quote},
    notes, page_context,
    reading::Article,
    research,
    storage::Store,
};
use serde::Serialize;
use serde_json::{Value, json};
use std::collections::{HashSet, VecDeque};
use std::io;

pub(super) struct Snapshot {
    pub url: String,
    namespace: u64,
    document: u64,
    pub choices: Vec<Choice>,
}

#[derive(Serialize)]
pub(super) struct Choice {
    key: String,
    kind: String,
    label: String,
    href: Option<String>,
    #[serde(skip)]
    node: u64,
}

#[derive(Serialize)]
pub(super) struct Source {
    pub url: String,
    title: String,
    host: String,
    matched: bool,
    partial: bool,
    passages: Vec<passages::Passage>,
}

impl Snapshot {
    pub fn read(expected: &str, title: &str, mut data: Value, goal: &str, testing: bool) -> io::Result<(Self, Source)> {
        let url = address(expected, testing)?;
        let title = clean(title, 200);
        page_context::may_share(&url, &title)?;
        if data["url"] != url || data["sensitive"] != false {
            return Err(bad(
                "The page changed or contains sensitive fields. Take over to continue.",
            ));
        }
        let namespace = data["namespace"].as_u64().filter(|&n| n != 0).ok_or_else(stale)?;
        let document = data["doc"].as_u64().filter(|n| *n > 0).ok_or_else(stale)?;
        let mut rows = data["controls"].take();
        let rows = rows.as_array_mut().filter(|r| r.len() <= 160).ok_or_else(stale)?;
        let terms = research::terms(goal);
        let mut words = HashSet::new();
        let mut nodes = HashSet::new();
        let mut choices = Vec::new();
        for row in rows.iter_mut() {
            let Some(node) = row["node"].as_u64().filter(|n| *n != 0 && nodes.insert(*n)) else {
                continue;
            };
            let kind = row["kind"].as_str().unwrap_or("");
            let Some(label) = row["label"].as_str().filter(|s| s.len() <= 800) else {
                continue;
            };
            if !matches!(kind, "link" | "section" | "reveal" | "search")
                || label.is_empty()
                || label.chars().count() > 160
                || label.chars().any(|c| c.is_control() && !c.is_ascii_whitespace())
                || label.contains(['\u{202e}', '\u{202d}', '\u{2066}', '\u{2067}', '\u{2068}', '\u{2069}'])
            {
                continue;
            }
            let href = if kind == "link" {
                let Some(raw) = row["href"].as_str() else { continue };
                let Ok(target) = address(raw, testing) else { continue };
                if target != raw || target == url {
                    continue;
                }
                Some(target)
            } else {
                None
            };
            if label.trim().is_empty() || !words.insert((kind.to_string(), label.to_string(), href.clone())) {
                continue;
            }
            let rank = passages::terms(label).iter().filter(|w| terms.contains(w)).count();
            choices.push((
                rank,
                Choice {
                    key: id(),
                    kind: kind.into(),
                    label: label.to_owned(),
                    href,
                    node,
                },
            ));
        }
        choices.sort_by_key(|(score, choice)| {
            (
                choice.kind != "search",
                std::cmp::Reverse(*score),
                choice.kind == "section",
            )
        });
        let choices = choices.into_iter().map(|(_, choice)| choice).collect::<Vec<_>>();
        let mut body = String::new();
        let mut partial = false;
        if let Ok(article) = Article::from_extracted(&url, &title, data) {
            let (_, content, clipped) = article.context();
            body = content;
            partial = clipped || body.len() > 128 * 1024;
            body.truncate(body.floor_char_boundary(128 * 1024));
        }
        let mut passages = passages::extract(&url, &body, &terms);
        let matched = !terms.is_empty() && !passages.is_empty();
        if !matched {
            if passages.is_empty() {
                passages = passages::extract(&url, &body, &[]);
            }
            passages.truncate(1);
        } else {
            passages.truncate(3);
        }
        let host = url::Url::parse(&url)
            .ok()
            .and_then(|u| u.host_str().map(str::to_owned))
            .ok_or_else(stale)?;
        let result = Source {
            url: url.clone(),
            title,
            host,
            matched,
            partial,
            passages,
        };
        Ok((
            Self {
                url,
                namespace,
                document,
                choices,
            },
            result,
        ))
    }

    // Outside callers receive just the text in the native sharing preview.
    // Never return the private choice key, node ID, DOM data or a live URL
    // after the owner has taken over the task.
    #[cfg(any(target_os = "macos", target_os = "linux"))]
    pub(super) fn share(&self, source: &Source) -> io::Result<String> {
        if source.url != self.url {
            return Err(stale());
        }
        let text = source
            .passages
            .iter()
            .map(|p| p.text.as_str())
            .collect::<Vec<_>>()
            .join("\n\n");
        let controls = self
            .choices
            .iter()
            .take(32)
            .map(|row| json!({"kind":row.kind,"label":row.label}))
            .collect::<Vec<_>>();
        let body = serde_json::to_string_pretty(&json!({
            "url":source.url,"title":source.title,"text":text,"controls":controls,
            "excerpts":true,"moreControls":self.choices.len() > controls.len()
        }))?;
        if body.len() > 40 * 1024
            || body
                .chars()
                .any(|c| matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'))
        {
            return Err(bad("This page cannot be shared"));
        }
        Ok(body)
    }

    #[cfg(any(target_os = "macos", target_os = "linux"))]
    pub(super) fn propose(&self, text: &str, query: Option<&str>) -> io::Result<VecDeque<Step>> {
        let mut rows = self
            .choices
            .iter()
            .take(32)
            .filter(|row| row.label == text && (row.kind == "search") == query.is_some());
        let choice = rows.next().ok_or_else(stale)?;
        if rows.next().is_some() {
            return Err(bad("Choose an unambiguous control"));
        }
        self.stage(&json!({"url":self.url,"key":choice.key,"value":query}))
    }

    pub fn stage(&self, p: &Value) -> io::Result<VecDeque<Step>> {
        if p["url"] != self.url {
            return Err(stale());
        }
        let choice = self.choices.iter().find(|c| p["key"] == c.key).ok_or_else(stale)?;
        let mut command = json!({
            "url": self.url, "namespace": self.namespace, "doc": self.document, "node": choice.node,
            "kind": choice.kind, "label": choice.label,
        });
        let mut next = VecDeque::new();
        let mut destination = self.url.clone();
        let label = clean(&choice.label, 160);
        let detail = match choice.kind.as_str() {
            "link" => {
                let url = choice.href.as_ref().ok_or_else(stale)?;
                command["href"] = json!(url);
                destination.clone_from(url);
                format!("Check the link “{label}” on this page")
            }
            "section" => format!("Scroll to “{label}”"),
            "reveal" => format!("Expand “{label}”. The site can respond to this change."),
            "search" => {
                let value = p["value"].as_str().map(str::trim).unwrap_or_default();
                if value.chars().count() > 160 || clean(value, 160) != value || page_context::sensitive_detail(value) {
                    return Err(bad("Use up to 160 characters without links or private details"));
                }
                command["value"] = json!(value);
                format!("Type “{value}” in “{label}”. The site can receive this text immediately. No form submission.")
            }
            _ => return Err(stale()),
        };
        next.push_back(Step::Control {
            url: self.url.clone(),
            detail,
            command: format!("ghost:{command}"),
        });
        if choice.kind == "link" {
            next.push_back(Step::Visit(destination.clone()));
        }
        next.push_back(Step::Read(destination));
        Ok(next)
    }
}

pub(super) fn export(
    sources: &[Source],
    goal: &str,
    store: &Store,
    chat: &mut Chat,
    method: &str,
) -> io::Result<Value> {
    let goal = if goal.is_empty() { "Page findings" } else { goal };
    let mut markdown = format!("{}\n\n", quote(goal));
    let mut context = String::new();
    let mut count = 0usize;
    for source in sources.iter().filter(|s| !s.passages.is_empty()) {
        count += 1;
        let label = if source.title.is_empty() {
            &source.host
        } else {
            &source.title
        };
        markdown.push_str(&format!("## {count}. {}\n\n", quote(label)));
        context.push_str(&format!("[{count}] {}\n", source.host));
        for passage in &source.passages {
            let link = passage.link.replace('(', "%28").replace(')', "%29");
            markdown.push_str(&format!(
                "> {}\n\n[{}]({link})\n\n",
                quote(&passage.text),
                quote(&source.host)
            ));
            context.push_str(&passage.text);
            context.push_str("\n\n");
        }
    }
    if count == 0 {
        return Err(bad("Read a page with some text first"));
    }
    if method == "chat" {
        return chat.research(
            store,
            count,
            context,
            format!(
                "{goal}\n\nUse the excerpts as evidence, cite the source numbers and flag any missing information."
            ),
        );
    }
    let title: String = goal.replace(['/', '\\'], " ").chars().take(94).collect();
    let result = notes::call(
        store,
        "create",
        &json!({"title":format!("Task — {title}"),"markdown":markdown}),
    )?;
    Ok(json!({"ok":true,"id":result["doc"]["id"]}))
}
