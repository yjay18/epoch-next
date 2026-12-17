/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Address-field questions reach a fresh Chat document as unsent text. No
//! conversation, current tab, selected memories or provider are inherited.

use super::{Account, Chat, Store, Value, VecDeque, bad, field, id, invalid, io, json, valid_id};
use std::time::{Duration, Instant};
use zeroize::Zeroizing;

const TTL: Duration = Duration::from_secs(60);
const CAPACITY: usize = 4;
const MAX_INPUT: usize = 8192;

struct Draft {
    ticket: String,
    issued: Instant,
    text: Zeroizing<String>,
}

#[derive(Default)]
pub(super) struct Drafts(VecDeque<Draft>);

impl Drafts {
    fn prune(&mut self, now: Instant) {
        self.0.retain(|d| now.saturating_duration_since(d.issued) < TTL);
    }

    fn issue(&mut self, text: &str, now: Instant) -> io::Result<Value> {
        let text = text.trim();
        if text.is_empty() || text.len() > MAX_INPUT || text.contains('\0') {
            return Err(invalid("Use a shorter question, up to 8 KiB."));
        }
        self.prune(now);
        let ticket = id();
        self.0.push_front(Draft {
            ticket: ticket.clone(),
            issued: now,
            text: Zeroizing::new(text.to_owned()),
        });
        self.0.truncate(CAPACITY);
        Ok(json!({"ok":true,"ticket":ticket}))
    }

    fn take(&mut self, ticket: &str, now: Instant) -> io::Result<Value> {
        if !valid_id(ticket) {
            return Err(bad());
        }
        self.prune(now);
        let draft = self
            .0
            .iter()
            .position(|d| d.ticket == ticket)
            .and_then(|i| self.0.remove(i))
            .ok_or_else(|| invalid("This question has expired or was already opened."))?;
        Ok(json!({"ok":true,"text":draft.text.as_str()}))
    }
}

impl Account {
    pub(super) fn bar_mode(&self) -> Value {
        json!({"ok":true,"enabled":self.enabled,"ask":self.enabled && self.ask_bar})
    }
}

impl Chat {
    pub(super) fn bar(&mut self, store: &Store, method: &str, data: &Value) -> io::Result<Value> {
        let account = self.load(store)?;
        if method == "barMode" {
            return Ok(account.bar_mode());
        }
        account.require_enabled()?;
        if method == "setBarMode" {
            let mut next = account.clone();
            next.ask_bar = data["ask"].as_bool().ok_or_else(bad)?;
            let mode = next.bar_mode();
            self.commit(store, next)?;
            return Ok(mode);
        }
        match method {
            "barDraft" if !account.ask_bar => Err(invalid("Ask mode changed. Open the bar again.")),
            "barDraft" => self.drafts.issue(field(data, "text")?, Instant::now()),
            "takeDraft" => self.drafts.take(field(data, "ticket")?, Instant::now()),
            _ => Err(bad()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chat::ACCOUNT;

    #[test]
    fn drafts_are_ephemeral_one_use_and_bounded() {
        let mut drafts = Drafts::default();
        let now = Instant::now();
        for bad in ["  ", "a\0b", &"ė".repeat(4097)] {
            assert!(drafts.issue(bad, now).is_err());
        }
        let first = drafts.issue("question", now).unwrap();
        let last = (0..CAPACITY)
            .map(|i| drafts.issue(&format!(" ⚓ #{i} "), now).unwrap())
            .collect::<Vec<_>>();
        assert_eq!(drafts.0.len(), CAPACITY);
        assert!(drafts.take(first["ticket"].as_str().unwrap(), now).is_err());
        let ticket = last[0]["ticket"].as_str().unwrap();
        assert_eq!(drafts.take(ticket, now).unwrap()["text"], "⚓ #0");
        assert!(drafts.take(ticket, now).is_err());
        assert!(drafts.take(last[1]["ticket"].as_str().unwrap(), now + TTL).is_err());
        assert!(drafts.0.is_empty());
    }

    #[test]
    fn switching_modes_saves_only_the_preference_and_disabling_revokes_drafts() {
        let store = Store::new(std::env::temp_dir().join(format!("epoch-chat-bar-{}", id())));
        let mut chat = Chat::default();
        let request = json!({"text":"Why does sand squeak?","context":"Never attach me","thread":"no"});
        let ask = json!({"ask":true});
        assert!(chat.call(&store, "setBarMode", &ask).is_err());
        chat.call(&store, "enable", &json!({"enabled":true})).unwrap();
        assert_eq!(chat.call(&store, "barMode", &json!({})).unwrap()["ask"], false);
        assert!(chat.call(&store, "barDraft", &request).is_err());
        assert_eq!(chat.call(&store, "setBarMode", &ask).unwrap()["ask"], true);
        let first = chat.call(&store, "barDraft", &request).unwrap();
        assert!(!first.to_string().contains("sand"));
        assert!(chat.contexts.is_empty() && chat.pending.is_none());
        let mut restarted = Chat::default();
        assert_eq!(restarted.call(&store, "barMode", &json!({})).unwrap()["ask"], true);
        assert!(restarted.call(&store, "takeDraft", &first).is_err());
        let bytes = std::fs::read_to_string(store.root().join(ACCOUNT)).unwrap();
        assert!(
            !bytes.contains("sand") && !bytes.contains("attach") && !bytes.contains(first["ticket"].as_str().unwrap())
        );
        assert!(!store.root().join("chat/threads").exists());
        let text = chat.call(&store, "takeDraft", &first).unwrap();
        assert_eq!(text, json!({"ok":true,"text":"Why does sand squeak?"}));
        let second = chat.call(&store, "barDraft", &request).unwrap();
        chat.call(&store, "enable", &json!({"enabled":false})).unwrap();
        chat.call(&store, "enable", &json!({"enabled":true})).unwrap();
        assert_eq!(chat.call(&store, "barMode", &json!({})).unwrap()["ask"], false);
        assert!(chat.call(&store, "takeDraft", &second).is_err());
        let _ = std::fs::remove_dir_all(store.root());
    }
}
