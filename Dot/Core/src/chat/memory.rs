/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Explicit owner input only. Neither provider responses nor page attachments
//! can write these records. The native Chat session supplies the owner ID.

use super::{Account, EXPIRY_MS, bad, field, id, invalid, now, provider, valid_id};
use crate::sealed::{Purpose, Secret, seal, unseal};
use crate::storage::{Store, read_bytes};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::io;
use zeroize::{Zeroize, Zeroizing};

const FILE: &str = "chat/memories.dnm";
const MAX: usize = 100;
const BUDGET: usize = 1600;
const FILE_LIMIT: usize = 128 * 1024;

#[derive(Clone, Serialize, Deserialize)]
struct Entry {
    id: String,
    text: String,
}

impl Drop for Entry {
    fn drop(&mut self) {
        self.text.zeroize();
    }
}

struct Editor {
    owner: u64,
    key: Secret,
    revision: String,
    entries: Vec<Entry>,
    started: u64,
}

struct Selection {
    owner: u64,
    token: String,
    provider: String,
    model: String,
    thread: String,
    body: Zeroizing<String>,
    approved: u64,
}

#[derive(Default)]
pub(super) struct Memory {
    editor: Option<Editor>,
    selection: Option<Selection>,
}

fn expired() -> io::Error {
    invalid("Open Memories again and choose the details to share")
}

fn user(p: &Value) -> io::Result<u64> {
    p["owner"].as_u64().filter(|n| *n > 0).ok_or_else(bad)
}

// Reject common credential formats. This is a guardrail, not a way to
// decide that an arbitrary fact is safe to share with a provider.
fn detail(raw: &str) -> io::Result<&str> {
    let text = raw.trim();
    let lower = text.to_ascii_lowercase();
    let suspect = [
        "password",
        "passcode",
        "card number",
        "credit card",
        "api_key",
        "api-key",
        "api key",
        "token",
        "bearer ",
        "private key",
        "secret key",
        "one-time code",
        "security code",
        "github_pat_",
        "ghp_",
        "gho_",
        "sk-proj-",
        "sk-ant-",
        "://",
    ];
    let mut digits = 0;
    if text.is_empty()
        || text.chars().count() > 240
        || text
            .chars()
            .any(|c| c.is_control() || matches!(c, '<' | '>' | '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}'))
        || suspect.iter().any(|s| lower.contains(s))
        || lower
            .split(|ch: char| !ch.is_ascii_alphanumeric() && !matches!(ch, '-' | '_'))
            .any(|part| {
                matches!(part, "cvv" | "cvc" | "otp" | "pin")
                    || part.starts_with("sk-") && part.len() > 18
                    || part.len() >= 30 && part.bytes().any(|b| b.is_ascii_digit())
            })
        || text.bytes().any(|b| {
            if b.is_ascii_digit() {
                digits += 1;
            } else if b != b'-' && b != b' ' {
                digits = 0;
            }
            digits >= 13
        })
    {
        return Err(invalid(
            "Use one short detail without links, instructions, or credentials",
        ));
    }
    Ok(text)
}

impl Memory {
    fn expire(&mut self) {
        let cutoff = now().saturating_sub(EXPIRY_MS);
        if self.editor.as_ref().is_some_and(|x| x.started < cutoff) {
            self.editor = None;
        }
        if self.selection.as_ref().is_some_and(|x| x.approved < cutoff) {
            self.selection = None;
        }
    }

    pub(super) fn close(&mut self, owner: u64) {
        if self.editor.as_ref().is_some_and(|e| e.owner == owner) {
            self.editor = None;
        }
        if self.selection.as_ref().is_some_and(|e| e.owner == owner) {
            self.selection = None;
        }
    }

    fn available(&mut self, owner: u64) -> io::Result<()> {
        self.expire();
        if self.editor.as_ref().is_some_and(|e| e.owner != owner) {
            return Err(invalid("Close the memory editor in the other Chat tab first"));
        }
        Ok(())
    }

    pub(super) fn unlock(
        &mut self,
        store: &Store,
        account: &Account,
        slot: &str,
        key: Secret,
        create: bool,
        owner: u64,
    ) -> io::Result<()> {
        account.require_enabled()?;
        if owner == 0 || slot != account.namespace {
            return Err(bad());
        }
        self.available(owner)?;
        let entries = match read_bytes(store, FILE, FILE_LIMIT)? {
            Some(data) if !create => {
                let plain = unseal(Purpose::Memories, &key, slot, "details", &data)?;
                let saved: Vec<Entry> = serde_json::from_slice(&plain).map_err(|_| bad())?;
                if saved.len() > MAX || saved.iter().any(|e| !valid_id(&e.id) || detail(&e.text).is_err()) {
                    return Err(bad());
                }
                saved
            }
            None if create => vec![],
            _ => return Err(expired()),
        };
        self.close(owner);
        self.editor = Some(Editor {
            owner,
            key,
            revision: id(),
            entries,
            started: now(),
        });
        Ok(())
    }

    pub(super) fn call(&mut self, store: &Store, config: &Account, method: &str, p: &Value) -> io::Result<Value> {
        let owner = user(p)?;
        if method == "memoryClose" {
            self.close(owner);
            return Ok(json!({"ok":true}));
        }
        self.available(owner)?;
        if method == "memorySlot" {
            return Ok(json!({"ok":true, "slot":config.namespace, "create":!store.resolve(FILE)?.try_exists()?}));
        }
        let editor = self.editor.as_mut().filter(|e| e.owner == owner).ok_or_else(expired)?;
        if method != "memoryList" && p["revision"] != editor.revision {
            return Err(expired());
        }
        match method {
            "memoryList" => {}
            "memoryUse" => {
                config.verify(p)?;
                let model = config.choice().model;
                if !provider::valid_model(&model) {
                    return Err(invalid("Choose a model before attaching details"));
                }
                let thread = field(p, "id")?;
                if !thread.is_empty() && !valid_id(thread) {
                    return Err(bad());
                }
                let ids = p["ids"]
                    .as_array()
                    .filter(|v| !v.is_empty() && v.len() <= MAX)
                    .ok_or_else(bad)?;
                let mut selected = vec![];
                for id in ids {
                    let entry = editor.entries.iter().find(|e| e.id == *id).ok_or_else(expired)?;
                    if selected.contains(&&entry.text) {
                        return Err(bad());
                    }
                    selected.push(&entry.text);
                }
                let body = Zeroizing::new(serde_json::to_string(&selected)?);
                if body.chars().count() > BUDGET {
                    return Err(invalid("Select fewer details for a single message"));
                }
                let token = id();
                self.selection = Some(Selection {
                    owner,
                    token: token.clone(),
                    provider: config.provider.clone(),
                    model,
                    thread: thread.into(),
                    body,
                    approved: now(),
                });
                // A send needs only the approved selection, never the key.
                self.editor = None;
                return Ok(json!({"ok":true,"token":token,"count":ids.len()}));
            }
            "memorySave" | "memoryRemove" | "memoryClear" => {
                let mut next = editor.entries.clone();
                let replace = p["entry"].as_str().unwrap_or_default();
                if method == "memoryClear" {
                    if p["confirm"] != true {
                        return Err(bad());
                    }
                    next.clear();
                } else if method == "memoryRemove" {
                    let index = next.iter().position(|e| e.id == replace).ok_or_else(expired)?;
                    next.remove(index);
                } else {
                    let text = detail(field(p, "text")?)?;
                    if next
                        .iter()
                        .any(|e| e.id != replace && e.text.eq_ignore_ascii_case(text))
                    {
                        return Err(invalid("That detail is already saved"));
                    }
                    if !replace.is_empty() {
                        let found = next.iter_mut().find(|e| e.id == replace).ok_or_else(expired)?;
                        found.text.zeroize();
                        found.text = text.to_owned();
                    } else {
                        if next.len() >= MAX {
                            return Err(invalid("Remove a detail to make room"));
                        }
                        next.insert(
                            0,
                            Entry {
                                id: id(),
                                text: text.to_owned(),
                            },
                        );
                    }
                }
                let bytes = Zeroizing::new(serde_json::to_vec(&next)?);
                let encrypted = seal(Purpose::Memories, &editor.key, &config.namespace, "details", &bytes)?;
                if encrypted.len() > FILE_LIMIT {
                    return Err(invalid("These details are too large to save"));
                }
                store.write_bytes_no_backup(FILE, &encrypted)?;
                editor.entries = next;
                editor.revision = id();
                self.selection = None;
            }
            _ => return Err(bad()),
        }
        Ok(json!({"ok":true,"items":editor.entries,"revision":editor.revision}))
    }

    pub(super) fn prompt(&mut self, p: &Value) -> io::Result<Option<Zeroizing<String>>> {
        self.expire();
        let Some(token) = p["memory"].as_str().filter(|s| !s.is_empty()) else {
            return Ok(None);
        };
        let approved = self.selection.as_ref().ok_or_else(expired)?;
        if approved.owner != user(p)?
            || token != approved.token
            || p["provider"] != approved.provider
            || p["model"] != approved.model
            || p["id"] != approved.thread
        {
            return Err(expired());
        }
        Ok(Some(approved.body.clone()))
    }
}
