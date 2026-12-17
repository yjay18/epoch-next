/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Electron keeps the ordered tab lists in session.json, separately from
//! the Space names. Project each window into dormant layouts. No navigation
//! history, local-file grants, session cookies or live views are copied.
use super::*;
use crate::{profiles, storage::read_bytes};
use sha2::{Digest, Sha256};

const MAX_SESSION: usize = 8 * 1024 * 1024;
const MAX_INPUT_TABS: usize = 500;
const MAX_WINDOWS: usize = 8;

#[derive(Default)]
pub(crate) struct Incoming {
    layouts: Vec<Space>,
    pub(crate) skipped: usize,
    pub(crate) warning: bool,
}

fn private(value: &Value) -> bool {
    ["private", "incognito", "temporary", "homeItem"]
        .iter()
        .any(|key| value.get(*key).is_some_and(|v| v != false && !v.is_null()))
}

fn valid_key(key: &str) -> bool {
    !key.is_empty() && key.len() <= 16 && key.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit())
}

fn display_names(source: &Store) -> io::Result<Vec<(String, String)>> {
    let Some(bytes) = read_bytes(source, FILE, 256 * 1024)? else {
        return Ok(vec![]);
    };
    let names: Value = serde_json::from_slice(&bytes)?;
    let data = names["spaces"]
        .as_array()
        .filter(|_| names["v"] == 1)
        .ok_or_else(invalid)?;
    let mut seen = HashSet::new();
    Ok(data
        .iter()
        .filter_map(|s| {
            let id = s["id"].as_str()?;
            let name = label(s["name"].as_str()?).ok()?;
            (valid_key(id) && seen.insert(id)).then_some((id.to_owned(), name))
        })
        .take(MAX_SPACES)
        .collect())
}

fn convert(entry: &Value, source: &[Value]) -> Option<Tabs> {
    let mut sets = Vec::new();
    let mut tabs = Vec::new();
    let mut owners: HashMap<usize, usize> = HashMap::new();
    for (slot, raw) in source.iter().enumerate() {
        let Some(url) = raw["url"].as_str() else { continue };
        let title = raw["title"].as_str().filter(|s| s.len() <= 4096).unwrap_or_default();
        if private(raw) || url.len() > 4096 || page_context::may_share(url, title).is_err() {
            continue;
        }
        let pinned = raw["pinned"] == true;
        tabs.push(json!({"slot":slot,"url":url,"pinned":pinned,"active":raw["active"]==true,"title":title}));
        if !pinned && let Some(n) = raw["group"].as_u64().filter(|&n| n < 50) {
            owners.insert(slot, n as usize);
        }
    }
    if let Some(groups) = entry["groups"].as_array() {
        for (i, g) in groups.iter().take(50).enumerate() {
            let Some(color) = g["color"]
                .as_str()
                .and_then(|hex| profiles::COLORS.iter().position(|v| *v == hex))
            else {
                continue;
            };
            let mut slots: Vec<_> = owners.iter().filter_map(|(&k, &n)| (i == n).then_some(k)).collect();
            if slots.is_empty() {
                continue;
            }
            slots.sort_unstable();
            let name = page_context::display_text(g["name"].as_str().unwrap_or_default(), 40);
            let name = if name.is_empty() {
                format!("Group {}", i + 1)
            } else {
                name
            };
            sets.push(json!({"name":name,"color":color,"folded":g["collapsed"]==true,"slots":slots}));
        }
    }
    let mut splits = Vec::new();
    if let Some(pairs) = entry["splits"].as_array() {
        for pair in pairs.iter().take(MAX_INPUT_TABS / 2) {
            let (Some(a), Some(b)) = (pair["a"].as_u64(), pair["b"].as_u64()) else {
                continue;
            };
            let ratio = (pair["ratio"].as_f64().unwrap_or(0.5).clamp(0.2, 0.8) * 1000.0).round() as u32;
            splits.push(Pair {
                left: a,
                right: b,
                ratio,
            });
        }
    }
    Tabs::from_window(&json!({"tabs":tabs,"groups":sets,"splits":splits})).ok()
}

// The Electron limit is 500 tabs. Pack each complete split together when a
// Space needs several 128-tab parts. Pins keep their original relative order.
fn partition(tabs: Tabs) -> Vec<Tabs> {
    if tabs.tabs.len() <= MAX_TABS {
        return vec![tabs];
    }
    let mut partner = vec![None; tabs.tabs.len()];
    for pair in &tabs.splits {
        partner[pair.left as usize] = Some(pair.right as usize);
        partner[pair.right as usize] = Some(pair.left as usize);
    }
    let mut parts: Vec<Vec<usize>> = vec![vec![]];
    let mut seen = vec![false; tabs.tabs.len()];
    for (i, peer) in partner.into_iter().enumerate() {
        if seen[i] {
            continue;
        }
        if parts.last().unwrap().len() + 1 + usize::from(peer.is_some()) > MAX_TABS {
            parts.push(vec![]);
        }
        let part = parts.last_mut().unwrap();
        part.push(i);
        if let Some(j) = peer {
            part.push(j);
            seen[j] = true;
        }
    }
    parts
        .into_iter()
        .map(|mut part| {
            part.sort_unstable();
            let indices = part.iter().enumerate().map(|(i, &s)| (s as u64, i as u64)).collect();
            let focus = part.iter().position(|s| *s == tabs.focus).unwrap_or_default();
            let pages = part.iter().map(|&i| tabs.tabs[i].clone()).collect();
            Tabs::mapped(pages, focus, &tabs.splits, &tabs.groups, &indices)
        })
        .collect()
}

fn available_name(root: &str, taken: &mut HashSet<String>) -> String {
    if taken.insert(root.to_lowercase()) {
        return root.to_owned();
    }
    for n in 2.. {
        let suffix = format!(" · {n}");
        let mut length = suffix.encode_utf16().count();
        let base: String = root
            .chars()
            .take_while(|c| {
                length += c.len_utf16();
                length <= 24
            })
            .collect();
        let name = format!("{}{suffix}", base.trim_end());
        if taken.insert(name.to_lowercase()) {
            return name;
        }
    }
    unreachable!()
}

impl Incoming {
    pub(crate) fn scan(source: &Store, profile: &str) -> Self {
        let mut result = Self::default();
        if result.read(source, profile).is_err() {
            result.warning = true;
        }
        result
    }
    fn read(&mut self, source: &Store, profile: &str) -> io::Result<()> {
        let Some(bytes) = read_bytes(source, "session.json", MAX_SESSION)? else {
            return Ok(());
        };
        let session: Value = serde_json::from_slice(&bytes)?;
        if private(&session) {
            return Ok(());
        }
        if session["v"] == 1 {
            self.add(&session, profile, 0, "home", "Home");
            return Ok(());
        }
        if session["v"] != 2 || !session["spaces"].is_object() {
            return Err(invalid());
        }
        let names = display_names(source).unwrap_or_else(|_| {
            self.warning = true;
            Vec::new()
        });
        let peers = session["windows"].as_array().into_iter().flatten();
        for (i, w) in std::iter::once(&session).chain(peers).take(MAX_WINDOWS).enumerate() {
            let Some(spaces) = w["spaces"].as_object().filter(|_| !private(w)) else {
                continue;
            };
            let mut order = spaces.keys().filter(|k| valid_key(k)).collect::<Vec<_>>();
            order.sort_by_key(|k| {
                (
                    w["current"].as_str() != Some(k),
                    names.iter().position(|(id, _)| id == *k).unwrap_or(usize::MAX),
                )
            });
            for key in order.into_iter().take(MAX_SPACES) {
                let name = names
                    .iter()
                    .find(|(id, _)| id == key)
                    .map(|(_, n)| n.as_str())
                    .unwrap_or(key);
                self.add(&spaces[key], profile, i, key, name);
            }
        }
        Ok(())
    }

    fn add(&mut self, entry: &Value, profile: &str, window: usize, key: &str, name: &str) {
        let Some(rows) = entry["tabs"].as_array() else {
            self.warning = true;
            return;
        };
        self.skipped += rows.len();
        if private(entry) || rows.len() > MAX_INPUT_TABS {
            return;
        }
        let Some(all) = convert(entry, rows) else { return };
        for (part, pages) in partition(all).into_iter().enumerate() {
            if self.layouts.len() >= MAX_SPACES || !pages.valid() {
                continue;
            }
            // Stable over repeated imports and user renames. Changing only
            // the focused page should never duplicate a saved layout.
            let mut identity = Sha256::new();
            identity.update(b"Dot Next saved Electron layout v1\0");
            let input = (profile, window, key, part, &pages.tabs, &pages.splits, &pages.groups);
            let Ok(bytes) = serde_json::to_vec(&input) else {
                continue;
            };
            identity.update(&bytes);
            let bytes = identity.finalize();
            let id = Uuid::from_slice(&bytes[..16]).unwrap().simple().to_string();
            let color = COLORS[self.layouts.len() % COLORS.len()].to_owned();
            self.skipped -= pages.tabs.len();
            self.layouts.push(Space {
                id,
                revision: uid(),
                name: name.to_owned(),
                color,
                at: 0,
                pages,
            });
        }
    }

    pub(crate) fn counts(&self) -> (usize, usize) {
        (
            self.layouts.len(),
            self.layouts.iter().map(|s| s.pages.tabs.len()).sum(),
        )
    }
}

impl Spaces {
    pub(crate) fn import(&mut self, store: &Store, incoming: &Incoming) -> io::Result<Value> {
        let mut catalog = Catalog::read(store)?;
        let mut taken: HashSet<_> = catalog.spaces.iter().map(|s| s.name.to_lowercase()).collect();
        let mut added = 0;
        let mut tabs = 0;
        let mut kept = 0;
        let mut full = 0;
        let mut bytes = serde_json::to_vec(&catalog)?.len();
        let now = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap_or_default()
            .as_millis() as u64;
        for layout in &incoming.layouts {
            if catalog.spaces.iter().any(|s| s.id == layout.id) {
                kept += 1;
                continue;
            }
            let mut layout = layout.clone();
            layout.name = available_name(&layout.name, &mut taken);
            layout.at = now;
            let size = serde_json::to_vec(&layout)?.len() + usize::from(!catalog.spaces.is_empty());
            if catalog.spaces.len() >= MAX_SPACES || bytes + size > MAX_FILE {
                full += layout.pages.tabs.len();
                continue;
            }
            bytes += size;
            added += 1;
            tabs += layout.pages.tabs.len();
            catalog.spaces.push(layout);
        }
        if added > 0 {
            self.commit(store, catalog)?;
        }
        Ok(json!({"spaces":added,"spaceTabs":tabs,"existingSpaces":kept,"overflowTabs":full}))
    }
}

#[cfg(test)]
mod tests;
