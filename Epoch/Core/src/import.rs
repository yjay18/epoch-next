/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{drawings, highlights, notes, reading, settings, spaces, storage::Store, with_state};
use serde_json::{Value, json};
use std::collections::{BTreeMap, HashMap, HashSet, VecDeque};
use std::fs::{self, File};
use std::io::{self, BufReader, Read};
use std::path::PathBuf;
use std::sync::Mutex;
use std::thread::JoinHandle;

fn error(message: &str) -> io::Error {
    io::Error::other(message)
}

pub(crate) fn source_root(temporary: bool) -> io::Result<Store> {
    if let Some(path) = std::env::var_os("EPOCH_IMPORT_FROM") {
        let path = PathBuf::from(path);
        if path.is_absolute() && path.is_dir() {
            return Ok(Store::new(path));
        }
        return Err(error("Import source is unavailable"));
    }
    if temporary {
        return Err(error("Set EPOCH_IMPORT_FROM to use import in a temporary profile"));
    }
    let home = std::env::var_os("HOME").ok_or_else(|| error("Import source is unavailable"))?;
    #[cfg(target_os = "macos")]
    let base = PathBuf::from(home).join("Library/Application Support");
    #[cfg(not(target_os = "macos"))]
    let base = std::env::var_os("XDG_CONFIG_HOME")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(home).join(".config"));
    electron_root(base)
}

fn electron_root(base: PathBuf) -> io::Result<Store> {
    ["Epoch Browser", "epoch-browser"]
        .into_iter()
        .map(|name| base.join(name))
        .find(|path| path.is_dir())
        .map(Store::new)
        .ok_or_else(|| error("Epoch Browser data was not found"))
}

pub(crate) fn open(store: &Store, relative: &str, limit: u64) -> io::Result<Option<File>> {
    let path = store.resolve(relative)?;
    let mut options = File::options();
    options.read(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    let file = match options.open(path) {
        Ok(file) => file,
        Err(err) if err.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(err) => return Err(err),
    };
    let metadata = file.metadata()?;
    if !metadata.is_file() {
        return Err(error("Invalid import file"));
    }
    if metadata.len() > limit {
        return Err(error(&format!("{relative} exceeds the import size limit")));
    }
    Ok(Some(file))
}

fn read(store: &Store, file: &str, limit: u64) -> io::Result<Option<Value>> {
    open(store, file, limit)?
        .map(|file| serde_json::from_reader(BufReader::new(file.take(limit))).map_err(io::Error::from))
        .transpose()
}

fn directory(store: &Store, relative: &str) -> io::Result<Vec<fs::DirEntry>> {
    match fs::read_dir(store.resolve(relative)?) {
        Ok(entries) => entries.collect(),
        Err(err) if err.kind() == io::ErrorKind::NotFound => Ok(Vec::new()),
        Err(err) => Err(err),
    }
}

pub(crate) struct Source {
    pub(crate) root: Store,
    pub(crate) profiles: BTreeMap<String, Value>,
    pub(crate) default: String,
}

impl Source {
    pub(crate) fn discover(root: Store) -> io::Result<Self> {
        let registry = read(&root, "profiles.json", 1024 * 1024)?.unwrap_or_default();
        let mut profiles = BTreeMap::new();
        for entry in directory(&root, "Profiles")? {
            let id = entry.file_name().to_string_lossy().into_owned();
            if !entry.file_type()?.is_dir()
                || (id != "default"
                    && (id.len() != 8 || !id.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit())))
            {
                continue;
            }
            let meta = read(&root, &format!("Profiles/{id}/profile.json"), 256 * 1024)?
                .filter(Value::is_object)
                .ok_or_else(|| error("Cannot read Electron profile metadata"))?;
            let locked = meta["locked"] == true
                || registry["locks"]
                    .as_array()
                    .is_some_and(|locks| locks.contains(&json!(id)));
            profiles.insert(
                id.clone(),
                json!({
                    "id": id, "name": meta["name"].as_str().unwrap_or(&id),
                    "locked": locked, "createdAt": meta["createdAt"].as_u64().unwrap_or_default()
                }),
            );
        }
        if profiles.is_empty() {
            if root.resolve("Profiles")?.exists() || root.resolve("profiles.json")?.exists() {
                return Err(error("No Epoch Browser profiles found"));
            }
            profiles.insert("legacy".into(), json!({"id":"legacy","name":"Main"}));
        }
        let default = registry["last"]
            .as_str()
            .filter(|id| profiles.contains_key(*id))
            .or_else(|| {
                registry["order"]
                    .as_array()
                    .into_iter()
                    .flatten()
                    .filter_map(Value::as_str)
                    .find(|id| profiles.contains_key(*id))
            })
            .unwrap_or_else(|| {
                profiles
                    .iter()
                    .min_by_key(|(_, meta)| meta["createdAt"].as_u64())
                    .unwrap()
                    .0
            })
            .to_string();
        Ok(Self {
            root,
            profiles,
            default,
        })
    }

    fn scan(&self, id: &str) -> io::Result<Plan> {
        let profile = self
            .profiles
            .get(id)
            .ok_or_else(|| error("Unknown Epoch Browser profile"))?;
        if profile["locked"] == true {
            return Err(error("Unlock this profile in Epoch Browser before importing"));
        }
        let store = if id == "legacy" {
            self.root.clone()
        } else {
            Store::new(self.root.resolve(&format!("Profiles/{id}"))?)
        };
        Plan::read(store, self.root.root().to_path_buf(), id, profile)
    }
}

struct Plan {
    electron_root: PathBuf,
    source: Store,
    documents: Vec<(String, Value, &'static str)>,
    articles: Vec<(reading::Article, u32)>,
    highlights: Vec<highlights::Imported>,
    spaces: spaces::Incoming,
    bookmarks: VecDeque<Value>,
    history: VecDeque<Value>,
    updates: Value,
    info: Value,
}

fn visit_rows(value: Value, key: &str) -> io::Result<Vec<Value>> {
    if value.is_null() {
        return Ok(Vec::new());
    }
    if value["v"] != 1 || !value[key].is_array() {
        return Err(error("Invalid bookmarks or history file"));
    }
    let mut value = value;
    Ok(value[key]
        .take()
        .as_array_mut()
        .unwrap()
        .drain(..)
        .filter(|row| {
            row["url"]
                .as_str()
                .is_some_and(|url| url.len() <= 65536 && (url.starts_with("https://") || url.starts_with("http://")))
        })
        .collect())
}

// Older Electron profiles may have one aggregate per space. Epoch Next has one per URL.
fn merge_history(rows: Vec<Value>) -> VecDeque<Value> {
    const MAX_COUNT: i64 = 9_007_199_254_740_991;
    let mut by_url = HashMap::<String, usize>::new();
    let mut history = VecDeque::<Value>::new();
    for mut row in rows {
        let (Some(last), Some(count)) = (row["last"].as_i64(), row["count"].as_i64()) else { continue };
        if !(1..=MAX_COUNT).contains(&count) {
            continue;
        }
        // Never ship unrelated source fields or an unbounded page title to the UI thread.
        row.as_object_mut().unwrap().retain(|key, _| matches!(key.as_str(), "url" | "title" | "last" | "count"));
        if !row["title"].as_str().is_some_and(|s| s.len() <= 8192) {
            row.as_object_mut().unwrap().remove("title");
        }
        let url = row["url"].as_str().unwrap();
        if let Some(&index) = by_url.get(url) {
            let old = &mut history[index];
            let combined = (old["count"].as_i64().unwrap() + count).min(MAX_COUNT);
            if last >= old["last"].as_i64().unwrap() {
                *old = row;
            }
            old["count"] = json!(combined);
        } else {
            by_url.insert(url.to_owned(), history.len());
            history.push_back(row);
        }
    }
    history
}

fn valid_note(note: &Value) -> bool {
    let content = |record: &Value| record["title"].is_string() && record["markdown"].is_string();
    content(note)
        && note["updatedAt"].is_u64()
        && note["createdAt"].is_u64()
        && note["revisions"]
            .as_array()
            .is_some_and(|rows| rows.len() <= 30 && rows.iter().all(|row| content(row) && row["at"].is_u64()))
}

fn valid_drawing(drawing: &Value) -> bool {
    drawing["createdAt"].is_u64()
        && drawing["updatedAt"].is_u64()
        && drawings::check_elements(&drawing["scene"]["elements"]).is_ok()
}

impl Plan {
    fn read(source: Store, electron_root: PathBuf, id: &str, profile: &Value) -> io::Result<Self> {
        let mut documents = Vec::new();
        let mut malformed = 0;
        let mut destinations = HashSet::new();
        for (dir, kind) in [
            ("docs", "notes"),
            ("docs/drawings", "drawings"),
            ("drawings", "drawings"),
        ] {
            for entry in directory(&source, dir)? {
                let name = entry.file_name();
                let Some(file) = name.to_str() else { continue };
                let Some(id) = file.strip_suffix(".json").filter(|id| notes::valid_id(id)) else {
                    continue;
                };
                let destination = format!("{}/{file}", if kind == "notes" { "docs" } else { "docs/drawings" });
                if destinations.contains(&destination) {
                    continue;
                }
                match read(&source, &format!("{dir}/{file}"), 64 * 1024 * 1024) {
                    Ok(Some(value))
                        if value["id"] == id
                            && if kind == "notes" {
                                valid_note(&value)
                            } else {
                                valid_drawing(&value)
                            } =>
                    {
                        destinations.insert(destination.clone());
                        documents.push((destination, value, kind));
                    }
                    _ => malformed += 1,
                }
            }
        }
        for (file, alternative, key) in [
            ("docs/folders.json", "", "folders"),
            ("docs/templates.json", "", "templates"),
            ("docs/drawings/library.json", "drawings/library.json", "items"),
        ] {
            let record = read(&source, file, 24 * 1024 * 1024)?;
            let record = if record.is_none() && !alternative.is_empty() {
                read(&source, alternative, 8 * 1024 * 1024)?
            } else {
                record
            };
            if let Some(record) = record {
                let mut ids = HashSet::new();
                let valid = match key {
                    "templates" => record.as_array().is_some_and(|rows| {
                        rows.len() <= 100
                            && rows.iter().all(|row| {
                                row["title"].is_string()
                                    && row["markdown"].is_string()
                                    && row["id"].as_str().is_some_and(|id| notes::valid_id(id) && ids.insert(id))
                            })
                    }),
                    "items" => {
                        record["v"] == 1
                            && record["items"].as_array().is_some_and(|rows| {
                                rows.len() <= 60
                                    && rows.iter().all(|row| {
                                        row["name"].is_string() && drawings::check_elements(&row["elements"]).is_ok()
                                    })
                            })
                    }
                    _ => {
                        record["folders"].as_array().is_some_and(|rows| {
                            rows.len() <= 500
                                && rows.iter().all(|row| {
                                    row["id"].as_str().is_some_and(|id| notes::valid_id(id) && ids.insert(id)) && row["name"].is_string()
                                        && notes::check_folder(rows, &row["parentId"], &row["id"]).is_ok()
                                })
                        }) && record["preferences"].is_object()
                    }
                };
                if valid {
                    documents.insert(0, (file.into(), record, key));
                } else {
                    malformed += 1;
                }
            }
        }
        let mut articles = Vec::new();
        if let Some(value) = read(&source, "reading-list.json", 10 * 1024 * 1024)? {
            if let Some(rows) = value["items"].as_array().filter(|_| value["v"] == 1) {
                for row in rows.iter().take(200) {
                    match reading::electron(row) {
                        Ok(entry) => articles.push(entry),
                        Err(_) => malformed += 1,
                    }
                }
            } else {
                malformed += 1;
            }
        }
        let mut highlights = Vec::new();
        if let Some(value) = read(&source, "highlights.json", 8 * 1024 * 1024)? {
            if let Some(rows) = value["items"].as_array().filter(|_| value["v"] == 1) {
                for row in rows.iter().rev().take(5000) {
                    if let Some(entry) = highlights::electron(row) {
                        highlights.push(entry);
                    } else {
                        malformed += 1;
                    }
                }
            } else {
                malformed += 1;
            }
        }
        let data = read(&source, "settings.json", 256 * 1024)?.unwrap_or_default();
        let home = read(&source, "home-theme.json", 8192)?.unwrap_or_default();
        let (updates, skipped) = settings::electron_updates(&data, &home);
        let bookmarks = visit_rows(
            read(&source, "bookmarks.json", 64 * 1024 * 1024)?.unwrap_or_default(),
            "items",
        )?
        .into_iter()
        .filter(|row| row["id"].as_u64().is_some_and(|id| id > 0))
        .map(|row| {
            json!({"id":format!("epoch-electron-{id}-{}", row["id"]), "type":"bookmark",
                    "url":row["url"], "title":row["title"], "folder":row["folder"], "space":row["space"],
                    "dateAdded":row["at"], "lastModified":row["at"]})
        })
        .collect::<VecDeque<_>>();
        let history = merge_history(visit_rows(
            read(&source, "history.json", 64 * 1024 * 1024)?.unwrap_or_default(),
            "entries",
        )?);
        let spaces = spaces::Incoming::scan(&source, id);
        let (layouts, tabs) = spaces.counts();
        let info = json!({"profile":profile, "notes":documents.iter().filter(|(_,_,k)| *k=="notes").count(),
            "spaces":layouts, "spaceTabs":tabs, "excludedTabs":spaces.skipped, "sessionWarning":spaces.warning,
            "drawings":documents.iter().filter(|(_,_,k)| *k=="drawings").count(),
            "bookmarks":bookmarks.len(), "history":history.len(), "articles":articles.len(), "malformed":malformed,
            "highlights":highlights.len(),"settings":updates.as_object().unwrap().len(), "skipped":skipped});
        Ok(Self {
            electron_root,
            source,
            documents,
            articles,
            highlights,
            spaces,
            bookmarks,
            history,
            updates,
            info,
        })
    }

    fn install(&self, destination: &Store, include_spaces: bool) -> io::Result<Value> {
        let source_root = self.electron_root.canonicalize()?;
        let destination_root = destination.root().canonicalize()?;
        if destination_root.starts_with(&source_root) || source_root.starts_with(&destination_root) {
            return Err(error("Import source and destination overlap"));
        }
        let current = Source::discover(Store::new(&self.electron_root))?;
        let id = self.info["profile"]["id"].as_str().ok_or_else(|| error("Unknown Epoch Browser profile"))?;
        if !current.profiles.get(id).is_some_and(|profile| profile["locked"] != true) {
            return Err(error("The Electron profile is unavailable or locked"));
        }
        let _import_lock = destination.begin_import()?;
        let mut counts = json!({"notes":0,"drawings":0,"keptNotes":0,"keptDrawings":0,"missingAssets":0});
        let mut copied = HashSet::new();
        for (file, value, kind) in &self.documents {
            let existing = destination.read_json(file)?;
            let path_exists = destination.resolve(file)?.try_exists()?;
            if path_exists && existing.as_ref() != Some(value) && *kind != "folders" {
                increment_kept(&mut counts, kind);
                continue;
            }
            let serialized = serde_json::to_string(value)?;
            let mut assets = Vec::new();
            match *kind {
                "notes" => assets.extend(notes::note_assets(value)),
                "templates" => {
                    for template in value.as_array().unwrap() {
                        assets.extend(notes::asset_refs(template["markdown"].as_str().unwrap()));
                    }
                }
                "drawings" => {
                    assets.extend(asset_name(&value["preview"]));
                    assets.extend(drawing_assets(&value["scene"]["elements"]));
                }
                "items" => {
                    for item in value["items"].as_array().unwrap() {
                        assets.extend(drawing_assets(&item["elements"]));
                    }
                }
                _ => {}
            }
            for asset in assets {
                if copied.insert(asset.to_string()) {
                    let relative = format!("docs/assets/{asset}");
                    if !destination.resolve(&relative)?.try_exists()? {
                        if let Some(input) = open(&self.source, &relative, 64 * 1024 * 1024)? {
                            destination.import_file(&relative, input.take(64 * 1024 * 1024))?;
                        } else {
                            increment(&mut counts["missingAssets"]);
                        }
                    }
                }
            }
            // Merge folder IDs without replacing existing folders or workspace preferences.
            if *kind == "folders" && path_exists {
                with_state(|_| -> io::Result<()> {
                    let Some(mut merged) = destination.read_json(file)? else {
                        return Err(error("Cannot read existing Notes folders"));
                    };
                    let rows = merged["folders"]
                        .as_array_mut()
                        .ok_or_else(|| error("Invalid existing Notes folders"))?;
                    let mut ids = rows.iter().map(|entry| entry["id"].clone()).collect::<Vec<_>>();
                    let before = rows.len();
                    for entry in value["folders"].as_array().unwrap() {
                        if !ids.contains(&entry["id"]) {
                            ids.push(entry["id"].clone());
                            rows.push(entry.clone());
                        }
                    }
                    if rows.len() != before {
                        destination.write_json(file, &merged)?;
                    }
                    Ok(())
                })?;
                continue;
            }
            if !path_exists {
                if destination.import_file(file, serialized.as_bytes())? {
                    if matches!(*kind, "notes" | "drawings") {
                        increment(&mut counts[*kind]);
                    }
                } else if destination.read_json(file)?.as_ref() != Some(value) {
                    increment_kept(&mut counts, kind);
                }
            }
        }
        if !self.articles.is_empty() {
            let library = with_state(|s| {
                if s.notes.as_ref().is_some_and(|store| store.root() == destination.root()) {
                    s.reading.clone()
                } else {
                    Default::default()
                }
            });
            counts["articles"] = json!(0);
            for (item, scroll) in &self.articles {
                if library.lock().unwrap_or_else(|e| e.into_inner()).import(destination, item, *scroll)? {
                    increment(&mut counts["articles"]);
                }
            }
        }
        if !self.highlights.is_empty() {
            let index = with_state(|s| {
                if s.notes.as_ref().is_some_and(|store| store.root() == destination.root()) {
                    s.highlights.clone()
                } else {
                    Default::default()
                }
            });
            let added = index.lock().unwrap_or_else(|e| e.into_inner()).import(destination, &self.highlights)?;
            counts["highlights"] = json!(added);
        }
        if include_spaces && self.spaces.counts().0 > 0 {
            let spaces = with_state(|s| {
                if s.notes.as_ref().is_some_and(|store| store.root() == destination.root()) {
                    s.spaces.clone()
                } else {
                    Default::default()
                }
            });
            let result = spaces.lock().unwrap_or_else(|e| e.into_inner()).import(destination, &self.spaces)?;
            for key in ["spaces", "spaceTabs", "existingSpaces", "overflowTabs"] {
                counts[key] = result[key].clone();
            }
        }
        if self.updates.as_object().is_some_and(|obj| !obj.is_empty()) {
            counts["settings"] = json!(with_state(|state| state.store.apply_import(&self.updates)).map_err(io::Error::other)?);
        }
        counts["skipped"] = self.info["skipped"].clone();
        counts["malformed"] = self.info["malformed"].clone();
        Ok(counts)
    }
}

fn asset_name(value: &Value) -> Option<&str> {
    notes::strip_asset_prefix(value.as_str()?).filter(|asset| notes::valid_asset(asset))
}

fn drawing_assets(elements: &Value) -> impl Iterator<Item = &str> {
    elements
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|element| match element["type"].as_str() {
            Some("image") => asset_name(&element["ref"]),
            Some("card") => asset_name(&element["card"]["shot"]),
            _ => None,
        })
}

fn increment(value: &mut Value) {
    *value = json!(value.as_u64().unwrap_or_default() + 1);
}

fn increment_kept(counts: &mut Value, kind: &str) {
    match kind {
        "notes" => increment(&mut counts["keptNotes"]),
        "drawings" => increment(&mut counts["keptDrawings"]),
        _ => {}
    }
}

enum Job {
    Idle,
    Scanning(JoinHandle<io::Result<(Plan, Value)>>),
    Ready(Plan, Value),
    Importing(JoinHandle<io::Result<(Plan, Value)>>),
    Applying(Plan, Value),
}

static JOB: Mutex<Job> = Mutex::new(Job::Idle);

pub(crate) fn call(method: &str, data: &Value) -> Value {
    fn run(method: &str, data: &Value) -> io::Result<Value> {
        let mut job = JOB.lock().unwrap();
        match method {
            "abandon" => *job = Job::Idle,
            "find" if matches!(*job, Job::Idle | Job::Ready(..)) => {
                let temporary = data["temporary"].as_bool().unwrap_or(true);
                let selected = data["profile"].as_str().map(str::to_owned);
                *job = Job::Scanning(std::thread::spawn(move || {
                    let source = Source::discover(source_root(temporary)?)?;
                    let selected = selected.as_deref().unwrap_or(&source.default);
                    let plan = if source
                        .profiles
                        .get(selected)
                        .is_some_and(|profile| profile["locked"] == true)
                    {
                        Plan {
                            electron_root: source.root.root().to_path_buf(),
                            source: source.root.clone(),
                            documents: Vec::new(),
                            articles: Vec::new(),
                            highlights: Vec::new(),
                            spaces: spaces::Incoming::default(),
                            bookmarks: VecDeque::new(),
                            history: VecDeque::new(),
                            updates: json!({}),
                            info: json!({"profile":source.profiles[selected], "locked":true}),
                        }
                    } else {
                        source.scan(selected)?
                    };
                    Ok((plan, json!(source.profiles.values().collect::<Vec<_>>())))
                }));
            }
            "find" if matches!(*job, Job::Scanning(_) | Job::Importing(_) | Job::Applying(..)) => {}
            "start" if matches!(*job, Job::Ready(..)) => {
                let destination =
                    with_state(|state| state.notes.clone()).ok_or_else(|| error("Import storage is unavailable"))?;
                let Job::Ready(plan, _) = std::mem::replace(&mut *job, Job::Idle) else {
                    unreachable!()
                };
                if plan.info["locked"] == true || data["profile"] != plan.info["profile"]["id"] {
                    return Err(error("Find the profile before importing"));
                }
                let include_spaces = data["includeSpaces"] == true;
                *job = Job::Importing(std::thread::spawn(move || {
                    let result = plan.install(&destination, include_spaces)?;
                    Ok((plan, result))
                }));
            }
            "status" => {
                match std::mem::replace(&mut *job, Job::Idle) {
                    Job::Scanning(worker) if worker.is_finished() => {
                        let (plan, profiles) = worker.join().map_err(|_| error("Profile scan failed"))??;
                        *job = Job::Ready(plan, profiles);
                    }
                    Job::Importing(worker) if worker.is_finished() => {
                        let (plan, counts) = worker.join().map_err(|_| error("Import failed"))??;
                        *job = Job::Applying(plan, counts);
                    }
                    other => *job = other,
                }
                match &mut *job {
                    Job::Ready(plan, profiles) => {
                        return Ok(json!({"state":"ready","found":plan.info,"profiles":profiles}));
                    }
                    Job::Applying(plan, counts) => {
                        if !plan.bookmarks.is_empty() {
                            let count = plan.bookmarks.len().min(512);
                            let rows = plan.bookmarks.drain(..count).collect::<Vec<_>>();
                            return Ok(json!({"state":"applying","bookmarkRows":rows,"lastBookmarks":plan.bookmarks.is_empty()}));
                        }
                        if !plan.history.is_empty() {
                            // One SQLite transaction per UI turn. Keep long URLs from making
                            // a single turn expensive even on a large profile.
                            let mut bytes = 0;
                            let len = plan.history.iter().take(256).take_while(|row| {
                                bytes += row["url"].as_str().unwrap().len() + row["title"].as_str().map_or(0, str::len);
                                bytes <= 128 * 1024
                            }).count();
                            let mut reply = json!({"state":"applying"});
                            reply["historyRows"] = Value::Array(plan.history.drain(..len).collect());
                            return Ok(reply);
                        }
                        let result = json!({"state":"done","result":counts});
                        *job = Job::Idle;
                        return Ok(result);
                    }
                    Job::Idle => return Err(error("Find an Epoch Browser profile first")),
                    _ => {}
                }
            }
            _ => return Err(error("Import is busy or needs a profile scan")),
        }
        Ok(json!({"state":"working"}))
    }

    run(method, data).unwrap_or_else(|err| json!({"state":"error","message":err.to_string()}))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn electron_folder_and_keychain_service_match() -> io::Result<()> {
        let base = std::env::temp_dir().join(format!("epoch-import-{}", uuid::Uuid::new_v4()));
        fs::create_dir_all(base.join("Dot"))?;
        assert!(electron_root(base.clone()).is_err());
        for (folder, service) in [("epoch-browser", "epoch-browser Safe Storage"), ("Epoch Browser", "Epoch Browser Safe Storage")] {
            fs::create_dir(base.join(folder))?;
            let src = electron_root(base.clone())?;
            assert_eq!(src.root(), base.join(folder));
            assert_eq!(crate::companion::storage_service(&src), service);
        }
        fs::remove_dir_all(base)
    }

    #[test]
    fn electron_records_resume_without_replacing_existing_data() -> io::Result<()> {
        let scratch = std::env::temp_dir().join(format!("epoch-electron-import-{}", std::process::id()));
        fs::create_dir(&scratch)?;
        struct Cleanup(PathBuf);
        impl Drop for Cleanup {
            fn drop(&mut self) {
                let _ = fs::remove_dir_all(&self.0);
            }
        }
        let _cleanup = Cleanup(scratch.clone());
        let root = Store::new(scratch.join("source"));
        let dst = Store::new(scratch.join("destination"));
        fs::create_dir(dst.root())?;
        root.write_json(
            "profiles.json",
            &json!({"v":1,"last":"12345678","order":["default","12345678"]}),
        )?;
        let source = Store::new(root.root().join("Profiles/12345678"));
        source.write_json("profile.json", &json!({"v":1,"id":"12345678","name":"Fixture"}))?;
        root.write_json("Profiles/default/profile.json", &json!({"name":"Main","locked":true}))?;
        let asset = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.png";
        let note = json!({"id":"aaaaaaaaaaaaaaaa","createdAt":0,"updatedAt":1,"title":"Fixture",
            "markdown":"Current","by":"owner","deletedAt":2,
            "revisions":[{"title":"Earlier","markdown":format!("![](dot-asset:{asset})"),"at":0,"by":"owner"}]});
        source.write_json("docs/aaaaaaaaaaaaaaaa.json", &note)?;
        source.write_bytes_no_backup("docs/bbbbbbbbbbbbbbbb.json", b"{bad")?;
        source.write_bytes_no_backup(&format!("docs/assets/{asset}"), b"fixture asset")?;
        source.write_bytes_no_backup("docs/assets/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png", b"unreferenced")?;
        source.write_json(
            "drawings/cccccccccccccccc.json",
            &json!({"id":"cccccccccccccccc",
            "createdAt":0,"updatedAt":0,"scene":{"v":2,"paper":"white","elements":[]}}),
        )?;
        source.write_json("docs/folders.json", &json!({"folders":[],"preferences":{}}))?;
        source.write_json("highlights.json", &json!({"v":1,"items":[
            {"at":120,"title":"Source","url":"https://example.test/entry","quote":"lobster pots","prefix":"Two ","suffix":" sat on the pier."}
        ]}))?;
        source.write_json("reading-list.json", &json!({"v":1,"items":[
            {"id":1,"title":"Source","url":"https://example.test/entry","text":"First paragraph","read":true,"scroll":34}
        ]}))?;
        source.write_json(
            "bookmarks.json",
            &json!({"v":1,"items":[{"url":"https://example.test/","id":1}]}),
        )?;
        source.write_json(
            "history.json",
            &json!({"v":1,"entries":[{"url":"https://example.test/","count":40,"last":90,"space":"work"},
                {"url":"https://example.test/","count":2,"last":100,"space":"home","title":"Latest"}]}),
        )?;
        assert!(read(&source, "history.json", 10).unwrap_err().to_string().contains("history.json exceeds"));
        source.write_bytes_no_backup("profile.json", b"{bad")?;
        assert!(Source::discover(root.clone()).is_err());
        source.write_json("profile.json", &json!({"v":1,"id":"12345678","name":"Fixture"}))?;
        #[cfg(unix)]
        {
            std::os::unix::fs::symlink("history.json", source.root().join("linked.json"))?;
            assert!(open(&source, "linked.json", 1024).is_err());
        }
        let discovered = Source::discover(root)?;
        assert!(discovered.scan("../default").is_err());
        assert_eq!(discovered.default, "12345678");
        assert!(discovered.scan("default").is_err());
        let plan = discovered.scan(&discovered.default)?;
        assert_eq!(plan.info["malformed"], 1);
        assert_eq!(plan.info["bookmarks"], 1);
        assert_eq!(plan.info["articles"], 1);
        assert_eq!(plan.info["highlights"], 1);
        assert_eq!(plan.history.len(), 1);
        assert_eq!(plan.history[0]["count"], 42);
        assert_eq!(plan.history[0]["title"], "Latest");
        assert!(plan.install(&Store::new(source.root()), true).is_err());
        source.write_json("profile.json", &json!({"locked":true}))?;
        assert!(plan.install(&dst, true).is_err());
        source.write_json("profile.json", &json!({"locked":false}))?;
        // Simulate an interrupted run that published a note before the drawing.
        dst.write_json("docs/aaaaaaaaaaaaaaaa.json", &note)?;
        fs::write(dst.root().join(".electron-import.tmp"), b"unfinished")?;
        let result = plan.install(&dst, false)?;
        assert_eq!(result["articles"], 1);
        assert_eq!(result["highlights"], 1);
        assert!(!fs::read_to_string(dst.root().join("page-highlights.json"))?.contains("lobster"));
        assert!(!dst.root().join(".electron-import.tmp").exists());
        assert_eq!(result["notes"], 0);
        assert_eq!(result["keptNotes"], 0);
        assert_eq!(result["drawings"], 1);
        assert_eq!(
            fs::read(dst.resolve(&format!("docs/assets/{asset}"))?)?,
            b"fixture asset"
        );
        assert!(
            !dst.resolve("docs/assets/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb.png")?
                .exists()
        );
        let mut edited = note.clone();
        edited["title"] = json!("Edited in Epoch Next");
        dst.write_json("docs/aaaaaaaaaaaaaaaa.json", &edited)?;
        let repeat = plan.install(&dst, false)?;
        assert_eq!(repeat["articles"], 0);
        assert_eq!(repeat["highlights"], 0);
        assert_eq!(repeat["keptNotes"], 1);
        assert_eq!(repeat["drawings"], 0);
        assert_eq!(dst.read_json("docs/aaaaaaaaaaaaaaaa.json")?, Some(edited));
        assert_eq!(source.read_json("docs/aaaaaaaaaaaaaaaa.json")?, Some(note));
        Ok(())
    }

    #[test]
    fn maps_visible_city_shuffle_and_kinetic_choices_without_the_old_arrival_clock() {
        let home = |theme| settings::electron_updates(&Value::Null, &theme).0;
        assert_eq!(home(json!({"theme":"city","pinned":"nebula","shuffle":true})), json!({"home":"road"}));
        assert_eq!(home(json!({"theme":"dotted","pinned":null,"current":"kinetic","shape":2,"chosenAt":105,"shuffle":true})),
            json!({"home":"shuffle"}));
        assert_eq!(home(json!({"theme":"dotted","pinned":"kinetic","shape":4,"shuffle":true})),
            json!({"home":"kinetic","home_shape":4}));
        assert_eq!(home(json!({"pinned":null,"current":"kinetic","shape":99,"shuffle":false})),
            json!({"home":"kinetic"}));
        assert_eq!(home(json!({"theme":"foreign","pinned":"kinetic","shape":2})), json!({}));
    }

    #[test]
    fn maps_only_supported_valid_settings() {
        let (updates, skipped) = settings::electron_updates(
            &json!({"v":1,"apiKey":"fixture","siteKeywords":[{"keyword":"docs","template":"https://example.test/%s"}]}),
            &json!({"pinned":"road","current":"nebula","shuffle":false}),
        );
        assert_eq!(updates["home"], "road");
        assert_eq!(updates["site_keywords"][0]["keyword"], "docs");
        assert_eq!(skipped, ["apiKey", "home-theme.current", "home-theme.shuffle"]);
        let (invalid, _) = settings::electron_updates(
            &json!({"v":1,"siteKeywords":[{"keyword":"docs","template":"invalid"}]}),
            &json!({"pinned":"bad"}),
        );
        assert_eq!(invalid, json!({}));
    }
}
