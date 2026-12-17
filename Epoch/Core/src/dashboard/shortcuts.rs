/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Commands are profile data. The generic omnibox resolver also runs in
//! private windows, so it only knows about the fixed /dash prefix.
use super::*;
use crate::bar;
use std::collections::VecDeque;
use std::time::{Duration, Instant};

#[derive(Default)]
pub(super) struct Drafts(VecDeque<(Instant, String, String)>);

fn base(name: &str) -> String {
    let mut out = String::from("/");
    let mut gap = false;
    for c in name.chars().flat_map(char::to_lowercase) {
        if c.is_alphanumeric() {
            if gap && out.len() > 1 {
                out.push('-');
            }
            gap = false;
            out.push(c);
        } else {
            gap = true;
        }
    }
    if out.len() == 1 {
        out.push_str("board");
    }
    out
}

fn valid_suffix(command: &str, stem: &str) -> bool {
    command == stem
        || command
            .strip_prefix(stem)
            .and_then(|tail| tail.strip_prefix('-'))
            .and_then(|n| n.parse::<usize>().ok())
            .is_some_and(|i| (2..=MAX_BOARDS + 1).contains(&i) && command == format!("{stem}-{i}"))
}

impl Catalog {
    pub(super) fn update_commands(&mut self) {
        // Preserve previously assigned suffixes even if an earlier board
        // was deleted. Never trust a stored alias to shadow a browser action.
        let mut used = HashSet::new();
        for board in &mut self.boards {
            let cmd = &mut board.command;
            if BUILTINS.contains(&board.id.as_str()) {
                *cmd = format!("/{}", board.id);
            } else if !valid_suffix(cmd, &base(&board.name)) || bar::reserved_command(cmd) || !used.insert(cmd.clone())
            {
                cmd.clear();
            }
        }
        for board in &mut self.boards {
            if !board.command.is_empty() {
                continue;
            }
            let stem = base(&board.name);
            let mut cmd = stem.clone();
            let mut i = 1;
            while bar::reserved_command(&cmd) || !used.insert(cmd.clone()) {
                i += 1;
                cmd = format!("{stem}-{i}");
            }
            board.command = cmd;
        }
    }
}

impl Dashboards {
    pub(super) fn catalog(&mut self, store: &Store) -> io::Result<&Catalog> {
        if self.catalog.is_none() {
            self.catalog = Some(Catalog::read(store)?);
        }
        self.catalog.as_ref().ok_or_else(corrupt)
    }

    pub(crate) fn command_prefix(input: &str) -> bool {
        input
            .trim()
            .strip_prefix('/')
            .is_some_and(|word| word.len() <= 160 && word.chars().all(|c| c.is_alphanumeric() || c == '-'))
    }

    pub(crate) fn suggest(&mut self, store: &Store, input: &str, limit: usize, results: &mut Option<Value>) {
        let prefix = input.trim().to_lowercase();
        let Ok(catalog) = self.catalog(store) else { return };
        let mut offset = 0;
        for board in &catalog.boards {
            if BUILTINS.contains(&board.id.as_str()) || !board.command.starts_with(&prefix) {
                continue;
            }
            let exact = board.command == prefix;
            let Some(items) = results.get_or_insert_with(|| Value::Array(Vec::new())).as_array_mut() else {
                return;
            };
            let first = items.iter().take_while(|r| r["exact"] == true).count();
            let index = if exact {
                0
            } else if prefix == "/" {
                (4 + offset).min(items.len())
            } else {
                (first + offset).min(items.len())
            };
            items.insert(
                index,
                json!({
                    "command":board.command,"url":format!("about:dashboard?id={}",board.id),
                    "title":format!("{} dashboard",board.name),"exact":exact,"draft":false
                }),
            );
            items.truncate(limit);
            if !exact {
                offset += 1;
            }
        }
    }

    pub(super) fn command(&mut self, store: &Store, method: &str, p: &Value) -> io::Result<Value> {
        let drafts = &mut self.drafts.0;
        drafts.retain(|(at, _, _)| at.elapsed() < Duration::from_secs(60));
        if method == "takeDraft" {
            let expired = || invalid("This draft expired. Use /dash new to start again.");
            let i = drafts
                .iter()
                .position(|(_, token, _)| p["token"] == *token)
                .ok_or_else(expired)?;
            let (_, _, name) = drafts.remove(i).ok_or_else(expired)?;
            return Ok(json!({"ok":true,"name":name}));
        }
        if p["private"] != false {
            return Err(invalid("Open dashboards in a regular window"));
        }
        let input = p["input"].as_str().unwrap_or("").trim();
        if let Some((create, name)) = bar::dashboard_input(input) {
            if (!name.is_empty() && !text(name, 32)) || input.len() > 4096 {
                return Err(invalid("Use a name of 1 to 32 characters"));
            }
            let catalog = self.catalog(store)?;
            if create {
                if catalog.boards.len() >= MAX_BOARDS {
                    return Err(invalid("Keep up to 12 dashboards"));
                }
                let drafts = &mut self.drafts.0;
                let token = id();
                if drafts.len() >= 4 {
                    drafts.pop_front();
                }
                drafts.push_back((Instant::now(), token.clone(), name.into()));
                return Ok(json!({"ok":true,"new":true,"url":format!("about:dashboard#new={token}")}));
            }
            let needle = name.to_lowercase();
            let board = catalog
                .boards
                .iter()
                .find(|b| b.name.to_lowercase() == needle)
                .or_else(|| catalog.boards.iter().find(|b| b.command[1..] == needle))
                .ok_or_else(|| invalid("No matching dashboard. Try /dash new to create one."))?;
            return Ok(json!({"ok":true,"url":format!("about:dashboard?id={}",board.id)}));
        }
        if Self::command_prefix(input) && !bar::reserved_command(input) {
            let alias = input.to_lowercase();
            if let Some(board) = self.catalog(store)?.boards.iter().find(|b| b.command == alias) {
                return Ok(json!({"ok":true,"url":format!("about:dashboard?id={}",board.id)}));
            }
        }
        Ok(json!({"ok":true,"match":false}))
    }
}
