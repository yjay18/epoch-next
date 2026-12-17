/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

struct Flight {
    start: Instant,
    board: String,
    watch: String,
    version: String,
}

#[derive(Default)]
pub(in crate::dashboard) struct Checks(HashMap<String, Flight>);

impl Checks {
    #[cfg(test)]
    pub(super) fn expire_all(&mut self) {
        for flight in self.0.values_mut() {
            flight.start -= Duration::from_secs(30);
        }
    }

    fn active(&self, watch: &Watch) -> bool {
        self.0
            .values()
            .any(|f| f.watch == watch.id && f.version == watch.version)
    }

    fn issue(&mut self, board: &Board, watch: &Watch) -> io::Result<Value> {
        if watch.paused || self.active(watch) || self.0.len() >= MAX || page_context::may_share(&watch.url, "").is_err()
        {
            return Err(invalid("Check already running or unavailable"));
        }
        let token = id();
        self.0.insert(
            token.clone(),
            Flight {
                start: Instant::now(),
                board: board.id.clone(),
                watch: watch.id.clone(),
                version: watch.version.clone(),
            },
        );
        Ok(json!({"ok":true,"job":{"token":token,"url":watch.url,"locator":watch.locator}}))
    }

    fn due(&mut self, catalog: &Catalog, now: u64) -> io::Result<Value> {
        let earliest = catalog
            .boards
            .iter()
            .flat_map(|b| b.watches.iter().map(move |w| (b, w)))
            .filter(|(_, watch)| !watch.paused && watch.interval > 0 && !self.active(watch))
            .map(|(board, watch)| {
                let wait = if watch.attempted > now.saturating_add(86_400_000) {
                    0
                } else {
                    watch
                        .attempted
                        .saturating_add(u64::from(watch.interval) * 60_000)
                        .saturating_sub(now)
                };
                (wait, board, watch)
            })
            .min_by_key(|(wait, _, _)| *wait);
        match earliest {
            None if self.0.is_empty() => Ok(json!({"ok":true,"wait":null})),
            None => Ok(json!({"ok":true,"wait":12000})),
            Some((0, board, watch)) => self.issue(board, watch),
            Some((wait, _, _)) => Ok(json!({"ok":true,"wait":wait.min(86_400_000)})),
        }
    }
}

fn lookup(catalog: &Catalog, request: &Value) -> io::Result<(usize, usize)> {
    let board = catalog
        .boards
        .iter()
        .position(|b| request["id"] == b.id)
        .ok_or_else(stale)?;
    let index = catalog.boards[board]
        .watches
        .iter()
        .position(|w| request["watch"] == w.id && request["version"] == w.version)
        .ok_or_else(stale)?;
    Ok((board, index))
}

fn preview(catalog: &Catalog, reading: &Watch) -> Value {
    let full = catalog.boards.iter().map(|b| b.watches.len()).sum::<usize>() >= MAX;
    let boards=catalog.boards.iter().map(|board|{
        let same=board.watches.iter().filter(|w|w.url==reading.url)
            .map(|w|json!({"watch":w.id,"version":w.version,"label":w.label,"interval":w.interval})).collect::<Vec<_>>();
        json!({"id":board.id,"name":board.name,"revision":board.revision,"full":full||board.watches.len()>=PER_BOARD,"same":same})
    }).collect::<Vec<_>>();
    json!({"ok":true,"boards":boards,"intervals":INTERVALS,"value":reading.history[0].value,
        "host":host(&reading.url),"label":reading.label,"numeric":reading.locator.units.is_some()})
}

fn add(catalog: &mut Catalog, p: &Value, mut reading: Watch) -> io::Result<usize> {
    let total = catalog.boards.iter().map(|b| b.watches.len()).sum::<usize>();
    let index = catalog
        .boards
        .iter()
        .position(|b| p["id"] == b.id && p["revision"] == b.revision)
        .ok_or_else(stale)?;
    let board = &mut catalog.boards[index];
    let replacing = p.get("watch").is_some();
    if board
        .watches
        .iter()
        .any(|w| w.url == reading.url && w.locator == reading.locator && p["watch"] != w.id)
    {
        return Err(invalid("That value is already on this dashboard"));
    }
    if replacing {
        let slot = board
            .watches
            .iter_mut()
            .find(|w| w.url == reading.url && p["watch"] == w.id && p["version"] == w.version)
            .ok_or_else(stale)?;
        // A re-pick can change units or meaning. Start fresh including the alert baseline.
        reading.id = slot.id.clone();
        *slot = reading;
    } else {
        if total >= MAX || board.watches.len() >= PER_BOARD {
            return Err(invalid("Keep up to six watches per dashboard and sixteen in total"));
        }
        board.watches.push(reading);
    }
    if !board.widgets.contains(&Widget::Watches) {
        board.remember_layout();
        board.widgets.insert(0, Widget::Watches);
    }
    board.revision = id();
    Ok(index)
}

impl Dashboards {
    pub(in crate::dashboard) fn watch(
        &mut self,
        store: &Store,
        method: &str,
        p: &Value,
        now: u64,
    ) -> io::Result<Value> {
        if method == "watchStart" {
            let url = location(p)?;
            let raw = bar::watch_input(p["input"].as_str().unwrap_or_default()).ok_or_else(stale)?;
            let label = if raw.is_empty() {
                let name = host(&url);
                label(&name).unwrap_or_else(|_| "Page value".into())
            } else {
                label(raw)?
            };
            return Ok(json!({"ok":true,"label":label}));
        }
        self.catalog(store)?;
        let catalog = self.catalog.as_ref().ok_or_else(corrupt)?;
        let checks = &mut self.checks;
        checks.0.retain(|_, f| f.start.elapsed() < Duration::from_secs(12));
        let (next, index) = match method {
            "watchPreview" => return Ok(preview(catalog, &Watch::selected(p, now)?)),
            "watchCreate" => {
                let mut next = catalog.clone();
                let index = add(&mut next, p, Watch::selected(p, now)?)?;
                (next, index)
            }
            "watchDue" => return checks.due(catalog, now),
            "watchFinish" => {
                let token = p["token"].as_str().ok_or_else(stale)?;
                let f = checks.0.remove(token).ok_or_else(stale)?;
                let key = json!({"id":f.board,"watch":f.watch,"version":f.version});
                let (i, j) = lookup(catalog, &key)?;
                let mut next = catalog.clone();
                next.boards[i].watches[j].update(p, now);
                (next, i)
            }
            _ => {
                let (i, j) = lookup(catalog, p)?;
                let board = &catalog.boards[i];
                let item = &board.watches[j];
                match method {
                    "watchFetch" => return checks.issue(board, item),
                    "watchTarget" => {
                        page_context::may_share(&item.url, "")?;
                        return Ok(json!({"ok":true,"url":item.url}));
                    }
                    _ => {}
                }
                let mut next = catalog.clone();
                let board = &mut next.boards[i];
                let w = &mut board.watches[j];
                w.version = id();
                match method {
                    "watchSettings" => w.settings(p, now)?,
                    "watchAck" => w.alert = None,
                    "watchPause" => {
                        w.paused = p["paused"].as_bool().ok_or_else(stale)?;
                        w.attempted = now;
                    }
                    "watchRemove" => {
                        board.watches.remove(j);
                        board.revision = id();
                    }
                    _ => return Err(stale()),
                }
                (next, i)
            }
        };
        // Changing a watch invalidates outstanding reads. Keep unrelated board
        // revisions stable when a timer, task editor or fresh watch is open.
        let result = self.save(store, next, index, now)?;
        let saved = self.catalog.as_ref().ok_or_else(corrupt)?;
        self.checks.0.retain(|_, f| {
            saved
                .boards
                .iter()
                .any(|b| b.id == f.board && b.watches.iter().any(|w| w.id == f.watch && w.version == f.version))
        });
        Ok(result)
    }
}
