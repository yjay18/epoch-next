/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Persistent Epoch Next settings stored in `<profile-data>/epoch-settings.json`.
//!
//! Read once when C++ passes the profile data directory, kept in memory, and written through
//! `crate::storage::Store` (atomic temp file, fsync, owner-only permissions, rolling backups).
//! Unknown keys survive round trips; a corrupt or non-object file is quarantined to
//! `epoch-settings.json.bad` when replaced and yields defaults on read.

use std::io;
use std::path::Path;

use serde_json::{Map, Value};

use crate::bar::{self, SiteKeyword};
use crate::storage;

pub(crate) mod home;

pub const FILE_NAME: &str = "epoch-settings.json";
const LEGACY_FILE_NAME: &str = "dot-settings.json";
pub const DEFAULT_HOME: &str = "nebula";
pub const HOME_OPTIONS: &[(&str, &str)] = &[
    ("shuffle", "Shuffle"),
    ("road", "Road"),
    ("kinetic", "Kinetic"),
    ("nebula", "Nebula"),
    ("pinscreen", "Pinscreen"),
    ("mercury", "Mercury"),
    ("orrery", "Orrery"),
    ("ferrofluid", "Ferrofluid"),
    ("weather", "Weather"),
    ("murmuration", "Murmuration"),
    ("terrain", "Terrain"),
    ("moire", "Moiré"),
    ("flipdot", "Flip-dot"),
    ("tide", "Tide"),
    ("eclipse", "Eclipse"),
    ("pulsar", "Pulsar"),
    ("bloom", "Bloom"),
    ("contour", "Contour"),
    ("lunar", "Lunar"),
];

pub fn is_valid_home(id: &str) -> bool {
    HOME_OPTIONS.iter().any(|(option_id, _)| *option_id == id)
}

pub fn is_valid_home_design(id: &str) -> bool {
    id != DEFAULT_HOME && is_valid_home(id)
}

pub fn is_home_url(url: &str) -> bool {
    home::valid_address(url)
}

pub fn home_new_tab_url(home: &str) -> String {
    home::address(if is_valid_home(home) { home } else { DEFAULT_HOME }, 1, false)
}

pub fn synced_new_tab_url(current_url: &str, home: &str) -> Option<String> {
    if !is_home_url(current_url) {
        return None;
    }
    let desired = home_new_tab_url(home);
    (desired != current_url).then_some(desired)
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Settings {
    pub quiet_launch: bool,
    pub bangs: bool,
    pub home: String,
    pub home_shape: u8,
    pub home_still: bool,
    pub site_keywords: Vec<SiteKeyword>,
    // Set only through the native consent path, never by `apply_json`, and kept out of snapshots.
    pub electron_logins: bool,
    pub electron_profile: Option<String>,
}

/// An Epoch Browser profile id as its importer discovers them.
pub(crate) fn valid_electron_profile(id: &str) -> bool {
    matches!(id, "default" | "legacy")
        || (id.len() == 8 && id.bytes().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit()))
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            quiet_launch: true,
            bangs: true,
            home: DEFAULT_HOME.to_string(),
            home_shape: 1,
            home_still: false,
            site_keywords: bar::default_site_keywords(),
            electron_logins: false,
            electron_profile: None,
        }
    }
}

fn home_options_to_json() -> Value {
    Value::Array(
        HOME_OPTIONS
            .iter()
            .map(|(id, name)| {
                let mut obj = Map::new();
                obj.insert("id".into(), Value::String((*id).to_string()));
                obj.insert("name".into(), Value::String((*name).to_string()));
                Value::Object(obj)
            })
            .collect(),
    )
}

fn parse_shape(value: &Value) -> Result<u8, &'static str> {
    value.as_u64().filter(|n| (1..=5).contains(n)).map(|n| n as u8)
        .ok_or("Choose a Kinetic shape from 1 to 5")
}

fn parse_and_validate_home(value: &Value) -> Result<String, &'static str> {
    let Some(id) = value.as_str() else {
        return Err("Unknown home design");
    };
    if !is_valid_home(id) {
        return Err("Unknown home design");
    }
    Ok(id.to_string())
}

fn site_keywords_to_json(rows: &[SiteKeyword]) -> Value {
    Value::Array(
        rows.iter()
            .map(|row| {
                let mut obj = Map::new();
                obj.insert("keyword".into(), Value::String(row.keyword.clone()));
                obj.insert("template".into(), Value::String(row.template.clone()));
                Value::Object(obj)
            })
            .collect(),
    )
}

fn parse_and_validate_site_keywords(value: &Value) -> Result<Vec<SiteKeyword>, &'static str> {
    let Value::Array(items) = value else {
        return Err("Use up to 64 site keywords");
    };
    let mut rows = Vec::with_capacity(items.len());
    for item in items {
        let Value::Object(obj) = item else {
            return Err("Enter a keyword and URL");
        };
        let (Some(keyword), Some(template)) = (
            obj.get("keyword").and_then(Value::as_str),
            obj.get("template").and_then(Value::as_str),
        ) else {
            return Err("Enter a keyword and URL");
        };
        rows.push(SiteKeyword {
            keyword: keyword.to_string(),
            template: template.to_string(),
        });
    }
    bar::validate_site_keywords(&rows)
}

impl Settings {
    fn from_map(map: &Map<String, Value>) -> Self {
        let defaults = Self::default();
        Self {
            quiet_launch: map
                .get("quiet_launch")
                .and_then(Value::as_bool)
                .unwrap_or(defaults.quiet_launch),
            bangs: map
                .get("bangs")
                .and_then(Value::as_bool)
                .unwrap_or(defaults.bangs),
            home: map
                .get("home")
                .and_then(|v| parse_and_validate_home(v).ok())
                .unwrap_or(defaults.home),
            home_shape: map.get("home_shape").and_then(|v| parse_shape(v).ok()).unwrap_or(defaults.home_shape),
            home_still: map.get("home_still").and_then(Value::as_bool).unwrap_or(defaults.home_still),
            site_keywords: map
                .get("site_keywords")
                .and_then(|v| parse_and_validate_site_keywords(v).ok())
                .unwrap_or(defaults.site_keywords),
            electron_profile: map.get("electron_profile").and_then(Value::as_str)
                .filter(|id| valid_electron_profile(id)).map(str::to_owned),
            electron_logins: map.get("electron_logins") == Some(&Value::Bool(true))
                && map.get("electron_profile").and_then(Value::as_str).is_some_and(valid_electron_profile),
        }
    }

    fn to_json_map(&self) -> Map<String, Value> {
        let mut map = Map::new();
        map.insert("quiet_launch".into(), Value::Bool(self.quiet_launch));
        map.insert("bangs".into(), Value::Bool(self.bangs));
        map.insert("home".into(), Value::String(self.home.clone()));
        map.insert("home_shape".into(), self.home_shape.into());
        map.insert("home_still".into(), self.home_still.into());
        map.insert("home_options".into(), home_options_to_json());
        map.insert(
            "site_keywords".into(),
            site_keywords_to_json(&self.site_keywords),
        );
        map
    }
}

#[derive(Debug, Default)]
pub struct Store {
    storage: Option<storage::Store>,
    // A failed initial read leaves this unset so the next write must reload the file.
    raw: Option<Map<String, Value>>,
    settings: Settings,
}

impl Store {
    pub fn open(data_dir: &Path) -> Self {
        let storage = storage::Store::new(data_dir);
        let raw = Self::load(&storage).ok();
        let settings = raw.as_ref().map(Settings::from_map).unwrap_or_default();
        Self {
            storage: Some(storage),
            raw,
            settings,
        }
    }

    pub fn quiet_launch(&self) -> bool {
        self.settings.quiet_launch
    }

    pub fn set_quiet_launch(&mut self, value: bool) -> io::Result<()> {
        let mut raw = self.staged_raw()?;
        raw.insert("quiet_launch".into(), Value::Bool(value));
        self.save(raw)
    }

    pub(crate) fn electron_logins(&self) -> (bool, Option<String>) {
        (self.settings.electron_logins, self.settings.electron_profile.clone())
    }

    pub(crate) fn set_electron_logins(&mut self, on: bool, profile: Option<&str>) -> io::Result<()> {
        if profile.is_some_and(|id| !valid_electron_profile(id)) || (on && profile.is_none()) {
            return Err(io::Error::other("Unknown Epoch Browser profile"));
        }
        let mut raw = self.staged_raw()?;
        raw.insert("electron_logins".into(), Value::Bool(on));
        match profile {
            Some(id) => raw.insert("electron_profile".into(), Value::String(id.into())),
            None => raw.remove("electron_profile"),
        };
        self.save(raw)
    }

    pub fn bangs(&self) -> bool {
        self.settings.bangs
    }

    pub fn home(&self) -> &str {
        &self.settings.home
    }

    pub fn site_keywords(&self) -> &[SiteKeyword] {
        &self.settings.site_keywords
    }

    pub fn snapshot_value(&self) -> Value {
        Value::Object(self.settings.to_json_map())
    }

    pub fn snapshot_json(&self) -> String {
        self.snapshot_value().to_string()
    }

    pub fn snapshot_json_with_error(&self, error: Option<&str>) -> String {
        let mut map = self.settings.to_json_map();
        if let Some(message) = error {
            map.insert("error".into(), Value::String(message.to_string()));
        }
        Value::Object(map).to_string()
    }

    pub fn apply_json(&mut self, data: &str) -> Result<bool, String> {
        let Ok(Value::Object(updates)) = serde_json::from_str::<Value>(data) else {
            return Ok(false);
        };

        let next_quiet_launch = updates.get("quiet_launch").and_then(Value::as_bool);
        let next_bangs = updates.get("bangs").and_then(Value::as_bool);
        let next_still = updates.get("home_still")
            .map(|v| v.as_bool().ok_or("Choose still or animated Home")).transpose()?;
        let next_shape = updates.get("home_shape").map(parse_shape).transpose()?;
        let next_home = if let Some(val) = updates.get("home") {
            Some(parse_and_validate_home(val).map_err(str::to_string)?)
        } else {
            None
        };
        let next_site_keywords = if let Some(val) = updates.get("site_keywords") {
            Some(parse_and_validate_site_keywords(val).map_err(str::to_string)?)
        } else {
            None
        };

        if next_quiet_launch.is_none() && next_bangs.is_none() && next_home.is_none()
            && next_site_keywords.is_none() && next_still.is_none() && next_shape.is_none()
        {
            return Ok(false);
        }

        let mut raw = self.staged_raw().map_err(|err| err.to_string())?;
        if let Some(value) = next_quiet_launch {
            raw.insert("quiet_launch".into(), Value::Bool(value));
        }
        if let Some(value) = next_bangs {
            raw.insert("bangs".into(), Value::Bool(value));
        }
        if let Some(home) = next_home {
            raw.insert("home".into(), Value::String(home));
        }
        if let Some(shape) = next_shape {
            raw.insert("home_shape".into(), shape.into());
        }
        if let Some(still) = next_still {
            raw.insert("home_still".into(), still.into());
        }
        if let Some(rows) = next_site_keywords {
            raw.insert("site_keywords".into(), site_keywords_to_json(&rows));
        }
        self.save(raw).map_err(|err| err.to_string())?;
        Ok(true)
    }

    pub(crate) fn apply_import(&mut self, updates: &Value) -> Result<usize, String> {
        let Some(updates) = updates.as_object() else { return Ok(0) };
        let current = self.snapshot_value();
        let changed: Map<_, _> = updates.iter()
            .filter(|(key, value)| {
                if key.as_str() == "site_keywords" {
                    return parse_and_validate_site_keywords(value).is_ok_and(|rows| rows != self.site_keywords());
                }
                current.get(*key) != Some(*value)
            })
            .map(|(key, value)| (key.clone(), value.clone()))
            .collect();
        let count = changed.len();
        if count > 0 {
            self.apply_json(&Value::Object(changed).to_string())?;
        }
        Ok(count)
    }

    fn load(storage: &storage::Store) -> io::Result<Map<String, Value>> {
        let name = if storage.resolve(FILE_NAME)?.try_exists()? {
            FILE_NAME
        } else {
            LEGACY_FILE_NAME
        };
        Ok(storage
            .read_json_with(name, |value| match value {
                Value::Object(map) => Some(map),
                _ => None,
            })?
            .unwrap_or_default())
    }

    fn staged_raw(&self) -> io::Result<Map<String, Value>> {
        match (&self.raw, &self.storage) {
            (Some(raw), _) => Ok(raw.clone()),
            (None, Some(storage)) => Self::load(storage),
            (None, None) => Ok(Map::new()),
        }
    }

    fn save(&mut self, raw: Map<String, Value>) -> io::Result<()> {
        let value = Value::Object(raw);
        if let Some(storage) = &self.storage {
            storage.write_json_with(FILE_NAME, &value, |existing| existing.is_object())?;
        }
        let Value::Object(raw) = value else { unreachable!() };
        self.settings = Settings::from_map(&raw);
        self.raw = Some(raw);
        Ok(())
    }
}

pub(crate) fn electron_updates(data: &Value, theme: &Value) -> (Value, Vec<String>) {
    let mut updates = Map::new();
    let mut skipped = Vec::new();
    for (key, value) in data.as_object().into_iter().flatten() {
        match key.as_str() {
            "v" => {}
            "siteKeywords" if data["v"] == 1 && parse_and_validate_site_keywords(value).is_ok() => {
                updates.insert("site_keywords".into(), value.clone());
            }
            _ => skipped.push(key.clone()),
        }
    }
    // The City bundle has its own Road scene. A Dotted pin overrides
    // shuffle, and a shuffled "current" is only the last arrival.
    let city = theme["theme"] == "city";
    let dotted = theme["theme"] == "dotted" || theme.get("theme").is_none();
    let shuffle = dotted && theme["pinned"].is_null() && theme["shuffle"] == true;
    let design = if city {
        Some("road")
    } else if shuffle {
        Some("shuffle")
    } else if dotted {
        theme.get("pinned").and_then(Value::as_str)
            .or_else(|| theme.get("current").and_then(Value::as_str))
            .filter(|&id| is_valid_home(id))
    } else {
        None
    };
    if let Some(id) = design {
        updates.insert("home".into(), id.into());
        if id == "kinetic" && let Ok(shape) = parse_shape(&theme["shape"]) {
            updates.insert("home_shape".into(), shape.into());
        }
    }
    for key in theme.as_object().into_iter().flat_map(|map| map.keys()) {
        let used = match key.as_str() {
            "pinned" | "current" => theme[key].as_str() == design && design.is_some(),
            "theme" => design.is_some(),
            "shuffle" => shuffle,
            "shape" => updates.contains_key("home_shape"),
            _ => false,
        };
        if used {
            continue;
        }
        skipped.push(format!("home-theme.{key}"));
    }
    (Value::Object(updates), skipped)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::path::PathBuf;
    use std::sync::atomic::{AtomicU64, Ordering};

    static DIR_COUNTER: AtomicU64 = AtomicU64::new(0);

    struct ScratchDir(PathBuf);

    impl ScratchDir {
        fn new(label: &str) -> Self {
            let n = DIR_COUNTER.fetch_add(1, Ordering::Relaxed);
            let path = std::env::temp_dir().join(format!(
                "epoch-core-settings-{label}-{}-{n}",
                std::process::id()
            ));
            fs::create_dir_all(&path).unwrap();
            Self(path)
        }

        fn path(&self) -> &Path {
            &self.0
        }
    }

    impl Drop for ScratchDir {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn electron_logins_default_off_validate_and_stay_out_of_pages() {
        let dir = ScratchDir::new("electron-logins");
        let mut store = Store::open(dir.path());
        assert_eq!(store.electron_logins(), (false, None));
        assert!(store.set_electron_logins(true, None).is_err());
        assert!(store.set_electron_logins(true, Some("../x")).is_err());
        assert!(store.set_electron_logins(true, Some("ABCD1234")).is_err());
        store.set_electron_logins(true, Some("abcd1234")).unwrap();
        assert_eq!(Store::open(dir.path()).electron_logins(), (true, Some("abcd1234".into())));
        // Pages can neither see nor set it through the settings snapshot.
        assert!(store.snapshot_value().get("electron_logins").is_none());
        store.apply_json(r#"{"electron_logins":false,"electron_profile":"default","bangs":false}"#).unwrap();
        assert_eq!(store.electron_logins(), (true, Some("abcd1234".into())));
        store.set_electron_logins(false, Some("legacy")).unwrap();
        assert_eq!(store.electron_logins(), (false, Some("legacy".into())));
        std::fs::write(dir.path().join(FILE_NAME), r#"{"electron_logins":true,"electron_profile":"/etc"}"#).unwrap();
        assert_eq!(Store::open(dir.path()).electron_logins(), (false, None));
    }

    #[test]
    fn missing_file_yields_defaults_without_creating_file() {
        let dir = ScratchDir::new("missing");
        let store = Store::open(dir.path());
        assert!(store.quiet_launch());
        assert!(!dir.path().join(FILE_NAME).exists());
    }

    #[test]
    fn round_trip_persists_changes() {
        let dir = ScratchDir::new("roundtrip");
        let mut store = Store::open(dir.path());
        assert!(store.quiet_launch());

        store.set_quiet_launch(false).unwrap();
        assert!(!store.quiet_launch());

        let reopened = Store::open(dir.path());
        assert!(!reopened.quiet_launch());

        let mut reopened = reopened;
        reopened.set_quiet_launch(true).unwrap();
        assert!(Store::open(dir.path()).quiet_launch());
    }

    #[test]
    fn unknown_keys_survive_read_and_write() {
        let dir = ScratchDir::new("unknown");
        let path = dir.path().join(FILE_NAME);
        fs::write(
            &path,
            r#"{"quiet_launch": true, "home_theme": "road", "nested": {"count": 3}}"#,
        )
        .unwrap();

        let mut store = Store::open(dir.path());
        assert!(store.quiet_launch());
        store.set_quiet_launch(false).unwrap();

        let on_disk: Value = serde_json::from_slice(&fs::read(&path).unwrap()).unwrap();
        assert_eq!(on_disk["quiet_launch"], Value::Bool(false));
        assert_eq!(on_disk["home_theme"], Value::String("road".into()));
        assert_eq!(on_disk["nested"]["count"], Value::from(3));
    }

    #[test]
    fn corrupt_file_is_quarantined_and_yields_defaults_until_changed() {
        let dir = ScratchDir::new("corrupt");
        let path = dir.path().join(FILE_NAME);
        let bad_path = dir.path().join(format!("{FILE_NAME}.bad"));
        let corrupt = "{not valid json";
        fs::write(&path, corrupt).unwrap();

        let mut store = Store::open(dir.path());
        assert!(store.quiet_launch());
        assert_eq!(fs::read_to_string(&path).unwrap(), corrupt);
        assert!(!bad_path.exists());

        store.set_quiet_launch(false).unwrap();
        assert_eq!(fs::read_to_string(&bad_path).unwrap(), corrupt);
        let on_disk: Value = serde_json::from_slice(&fs::read(&path).unwrap()).unwrap();
        assert_eq!(on_disk["quiet_launch"], Value::Bool(false));
    }

    #[test]
    fn non_object_json_is_quarantined_and_yields_defaults() {
        let dir = ScratchDir::new("array");
        let path = dir.path().join(FILE_NAME);
        let bad_path = dir.path().join(format!("{FILE_NAME}.bad"));
        fs::write(&path, "[1, 2, 3]").unwrap();

        let mut store = Store::open(dir.path());
        assert!(store.quiet_launch());
        assert!(!bad_path.exists());
        store.set_quiet_launch(false).unwrap();
        assert_eq!(fs::read_to_string(&bad_path).unwrap(), "[1, 2, 3]");
    }

    #[test]
    fn read_error_refuses_write_and_retries_before_saving() {
        let dir = ScratchDir::new("read-error");
        let path = dir.path().join(FILE_NAME);
        fs::create_dir(&path).unwrap();
        let mut store = Store::open(dir.path());
        assert!(store.apply_json(r#"{"quiet_launch": false}"#).is_err());
        assert!(store.quiet_launch());
        assert!(path.is_dir());

        fs::remove_dir(&path).unwrap();
        fs::write(&path, r#"{"future_setting": 42}"#).unwrap();
        store.set_quiet_launch(false).unwrap();
        let saved: Value = serde_json::from_slice(&fs::read(path).unwrap()).unwrap();
        assert_eq!(saved["future_setting"], 42);
    }

    #[test]
    fn write_uses_storage_service_with_backups_and_no_temp_files() {
        let dir = ScratchDir::new("atomic");
        let path = dir.path().join(FILE_NAME);

        let mut store = Store::open(dir.path());
        store.set_quiet_launch(false).unwrap();

        #[cfg(unix)]
        let first_inode = {
            use std::os::unix::fs::{MetadataExt, PermissionsExt};
            let meta = fs::metadata(&path).unwrap();
            assert_eq!(meta.permissions().mode() & 0o777, 0o600);
            meta.ino()
        };

        store.set_quiet_launch(true).unwrap();

        #[cfg(unix)]
        {
            use std::os::unix::fs::MetadataExt;
            let second_inode = fs::metadata(&path).unwrap().ino();
            assert_ne!(
                first_inode, second_inode,
                "atomic rename should replace the file with a new inode"
            );
        }

        let mut entries: Vec<_> = fs::read_dir(dir.path())
            .unwrap()
            .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
            .collect();
        entries.sort();
        assert_eq!(
            entries,
            vec![FILE_NAME.to_string(), format!("{FILE_NAME}.bak.1")]
        );
    }

    #[test]
    fn bangs_and_site_keywords_round_trip_and_reject_invalid() {
        let dir = ScratchDir::new("bar");
        let path = dir.path().join(FILE_NAME);
        let mut store = Store::open(dir.path());
        assert!(store.bangs());
        assert_eq!(store.site_keywords().len(), 8);

        store
            .apply_json(r#"{"bangs": false, "site_keywords": [{"keyword": "Docs", "template": "https://docs.test/%s"}]}"#)
            .unwrap();
        assert!(!store.bangs());
        assert_eq!(store.site_keywords().len(), 1);
        assert_eq!(store.site_keywords()[0].keyword, "docs");

        let reopened = Store::open(dir.path());
        assert!(!reopened.bangs());
        assert_eq!(reopened.site_keywords(), store.site_keywords());

        let before = fs::read_to_string(&path).unwrap();
        assert!(
            store
                .apply_json(r#"{"site_keywords": [{"keyword": "", "template": "https://x.test/%s"}]}"#)
                .is_err()
        );
        assert!(
            store
                .apply_json(r#"{"site_keywords": [{"keyword": "x", "template": "https://x.test/no"}]}"#)
                .is_err()
        );
        assert_eq!(fs::read_to_string(&path).unwrap(), before);
        assert_eq!(store.site_keywords().len(), 1);
    }

    #[test]
    fn home_defaults_to_nebula_persists_valid_designs_and_refuses_unknown() {
        let dir = ScratchDir::new("home");
        let path = dir.path().join(FILE_NAME);
        let mut store = Store::open(dir.path());
        assert_eq!(store.home(), "nebula");
        assert!(!path.exists());

        assert!(store.apply_json(r#"{"home": "not-a-design"}"#).is_err());
        assert!(store.apply_json(r#"{"home": "field"}"#).is_err());
        assert!(store.apply_json(r#"{"home": 42}"#).is_err());
        assert_eq!(store.home(), "nebula");
        assert!(!path.exists());

        store.apply_json(r#"{"home": "road"}"#).unwrap();
        assert_eq!(store.home(), "road");
        assert_eq!(Store::open(dir.path()).home(), "road");

        let before = fs::read_to_string(&path).unwrap();
        assert!(store.apply_json(r#"{"home": "bogus"}"#).is_err());
        assert_eq!(store.home(), "road");
        assert_eq!(fs::read_to_string(&path).unwrap(), before);

        store.apply_json(r#"{"home": "nebula"}"#).unwrap();
        assert_eq!(Store::open(dir.path()).home(), "nebula");

        store.apply_json(r#"{"home":"kinetic","home_shape":5,"home_still":true}"#).unwrap();
        let reopened = Store::open(dir.path());
        assert_eq!(reopened.sync_home("about:newtab").unwrap(), "about:newtab?design=kinetic&shape=5&motion=still");
        assert!(reopened.sync_home("https://custom.test/").is_none());
        let bytes = fs::read(&path).unwrap();
        assert!(store.apply_json(r#"{"home":"shuffle","home_shape":7}"#).is_err());
        assert_eq!(fs::read(&path).unwrap(), bytes);
        store.apply_json(r#"{"home":"shuffle"}"#).unwrap();
        let reopened = Store::open(dir.path());
        assert_eq!(reopened.sync_home("about:newtab").unwrap(), "about:newtab?design=shuffle&motion=still");
        let bytes = fs::read(&path).unwrap();
        let mut session = home::Session::default();
        for _ in 0..50 {
            session.arrive(&reopened, r#"{"private":false,"kind":"tab"}"#).unwrap();
        }
        assert_eq!(fs::read(&path).unwrap(), bytes);
    }

    #[test]
    fn home_url_sync_preserves_custom_new_tab_urls() {
        assert!(is_home_url("about:newtab"));
        assert!(is_home_url("about:newtab?design=nebula"));
        assert!(is_home_url("about:newtab?design=road"));
        assert!(is_home_url("about:newtab?design=lunar"));
        assert!(!is_home_url("about:newtab?design=unknown"));
        assert!(!is_home_url("about:blank"));
        assert!(!is_home_url("https://example.com/"));

        assert_eq!(synced_new_tab_url("about:newtab", "nebula"), None);
        assert_eq!(
            synced_new_tab_url("about:newtab", "road"),
            Some("about:newtab?design=road".to_string())
        );
        assert_eq!(
            synced_new_tab_url("about:newtab?design=nebula", "nebula"),
            Some("about:newtab".to_string())
        );
        assert_eq!(
            synced_new_tab_url("about:newtab?design=lunar", "nebula"),
            Some("about:newtab".to_string())
        );
        assert_eq!(
            synced_new_tab_url("about:newtab?design=lunar", "lunar"),
            None
        );
        assert_eq!(
            synced_new_tab_url("https://example.com/", "lunar"),
            None
        );
    }

    #[test]
    fn loads_legacy_dot_settings_when_epoch_settings_is_absent() {
        let dir = ScratchDir::new("legacy");
        fs::write(dir.path().join(LEGACY_FILE_NAME), br#"{"home":"flipdot","bangs":false}"#).unwrap();

        let mut store = Store::open(dir.path());
        let loaded = store.snapshot_value();
        assert_eq!(loaded["home"], "flipdot");
        assert_eq!(loaded["bangs"], false);
        assert!(!dir.path().join(FILE_NAME).exists());

        store.apply_json(r#"{"quiet_launch":true}"#).unwrap();
        assert!(dir.path().join(FILE_NAME).is_file());
        let reloaded = Store::open(dir.path()).snapshot_value();
        assert_eq!(reloaded["home"], "flipdot");
        assert_eq!(reloaded["quiet_launch"], true);
    }
}
