/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Persistent Dot settings stored in `<profile-data>/dot-settings.json`.
//!
//! Read once when C++ passes the profile data directory, kept in memory, and written atomically via
//! a sibling temporary file plus rename. Unknown keys survive round trips; a missing or corrupt
//! file yields defaults without overwriting the file on disk until a setting is changed.

use std::fs::{self, OpenOptions};
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

use serde_json::{Map, Value};

use crate::bar::{self, SiteKeyword};

pub const FILE_NAME: &str = "dot-settings.json";
pub const DEFAULT_HOME: &str = "nebula";
pub const HOME_OPTIONS: &[(&str, &str)] = &[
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
    url == "about:newtab"
        || url
            .strip_prefix("about:newtab?design=")
            .is_some_and(is_valid_home)
}

pub fn home_new_tab_url(home: &str) -> String {
    if is_valid_home_design(home) {
        format!("about:newtab?design={home}")
    } else {
        "about:newtab".to_string()
    }
}

pub fn synced_new_tab_url(current_url: &str, home: &str) -> Option<String> {
    if !is_home_url(current_url) {
        return None;
    }
    let desired = home_new_tab_url(home);
    (desired != current_url).then_some(desired)
}

static TEMP_COUNTER: AtomicU64 = AtomicU64::new(0);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Settings {
    pub quiet_launch: bool,
    pub bangs: bool,
    pub home: String,
    pub site_keywords: Vec<SiteKeyword>,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            quiet_launch: true,
            bangs: true,
            home: DEFAULT_HOME.to_string(),
            site_keywords: bar::default_site_keywords(),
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
            site_keywords: map
                .get("site_keywords")
                .and_then(|v| parse_and_validate_site_keywords(v).ok())
                .unwrap_or(defaults.site_keywords),
        }
    }

    fn to_json_map(&self) -> Map<String, Value> {
        let mut map = Map::new();
        map.insert("quiet_launch".into(), Value::Bool(self.quiet_launch));
        map.insert("bangs".into(), Value::Bool(self.bangs));
        map.insert("home".into(), Value::String(self.home.clone()));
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
    path: Option<PathBuf>,
    raw: Map<String, Value>,
    settings: Settings,
}

impl Store {
    pub fn open(data_dir: &Path) -> Self {
        let path = data_dir.join(FILE_NAME);
        let raw = read_object(&path).unwrap_or_default();
        let settings = Settings::from_map(&raw);
        Self {
            path: Some(path),
            raw,
            settings,
        }
    }

    pub fn quiet_launch(&self) -> bool {
        self.settings.quiet_launch
    }

    pub fn set_quiet_launch(&mut self, value: bool) -> io::Result<()> {
        self.settings.quiet_launch = value;
        self.raw.insert("quiet_launch".into(), Value::Bool(value));
        self.save()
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

    pub fn snapshot_json(&self) -> String {
        Value::Object(self.settings.to_json_map()).to_string()
    }

    pub fn snapshot_json_with_error(&self, error: Option<&str>) -> String {
        let mut map = self.settings.to_json_map();
        if let Some(message) = error {
            map.insert("error".into(), Value::String(message.to_string()));
        }
        Value::Object(map).to_string()
    }

    pub fn apply_json(&mut self, data: &str) -> Result<(), String> {
        let Ok(Value::Object(updates)) = serde_json::from_str::<Value>(data) else {
            return Ok(());
        };

        let next_quiet_launch = updates.get("quiet_launch").and_then(Value::as_bool);
        let next_bangs = updates.get("bangs").and_then(Value::as_bool);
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

        let mut changed = false;
        if let Some(value) = next_quiet_launch {
            self.settings.quiet_launch = value;
            self.raw.insert("quiet_launch".into(), Value::Bool(value));
            changed = true;
        }
        if let Some(value) = next_bangs {
            self.settings.bangs = value;
            self.raw.insert("bangs".into(), Value::Bool(value));
            changed = true;
        }
        if let Some(home) = next_home {
            self.raw.insert("home".into(), Value::String(home.clone()));
            self.settings.home = home;
            changed = true;
        }
        if let Some(rows) = next_site_keywords {
            self.raw
                .insert("site_keywords".into(), site_keywords_to_json(&rows));
            self.settings.site_keywords = rows;
            changed = true;
        }
        if changed {
            self.save().map_err(|err| err.to_string())?;
        }
        Ok(())
    }

    fn save(&self) -> io::Result<()> {
        let Some(path) = &self.path else {
            return Ok(());
        };
        let mut bytes = serde_json::to_vec_pretty(&Value::Object(self.raw.clone()))
            .map_err(io::Error::other)?;
        bytes.push(b'\n');
        write_atomic(path, &bytes)
    }
}

fn read_object(path: &Path) -> Option<Map<String, Value>> {
    let bytes = fs::read(path).ok()?;
    match serde_json::from_slice::<Value>(&bytes).ok()? {
        Value::Object(map) => Some(map),
        _ => None,
    }
}

fn write_atomic(path: &Path, bytes: &[u8]) -> io::Result<()> {
    let parent = path
        .parent()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "settings path has no parent"))?;
    fs::create_dir_all(parent)?;

    let pid = std::process::id();
    let seq = TEMP_COUNTER.fetch_add(1, Ordering::Relaxed);
    let temp_path = parent.join(format!(".{FILE_NAME}.{pid}.{seq}.tmp"));

    let write_result = (|| -> io::Result<()> {
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .open(&temp_path)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        Ok(())
    })();

    if let Err(err) = write_result {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    if let Err(err) = fs::rename(&temp_path, path) {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::AtomicU64;

    static DIR_COUNTER: AtomicU64 = AtomicU64::new(0);

    struct ScratchDir(PathBuf);

    impl ScratchDir {
        fn new(label: &str) -> Self {
            let n = DIR_COUNTER.fetch_add(1, Ordering::Relaxed);
            let path = std::env::temp_dir().join(format!(
                "dot-core-settings-{label}-{}-{n}",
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
    fn corrupt_file_yields_defaults_without_overwriting_until_changed() {
        let dir = ScratchDir::new("corrupt");
        let path = dir.path().join(FILE_NAME);
        let corrupt = "{not valid json";
        fs::write(&path, corrupt).unwrap();

        let mut store = Store::open(dir.path());
        assert!(store.quiet_launch());
        assert_eq!(fs::read_to_string(&path).unwrap(), corrupt);

        store.set_quiet_launch(false).unwrap();
        let on_disk: Value = serde_json::from_slice(&fs::read(&path).unwrap()).unwrap();
        assert_eq!(on_disk["quiet_launch"], Value::Bool(false));
    }

    #[test]
    fn non_object_json_yields_defaults_without_overwriting() {
        let dir = ScratchDir::new("array");
        let path = dir.path().join(FILE_NAME);
        fs::write(&path, "[1, 2, 3]").unwrap();

        let store = Store::open(dir.path());
        assert!(store.quiet_launch());
        assert_eq!(fs::read_to_string(&path).unwrap(), "[1, 2, 3]");
    }

    #[test]
    fn write_uses_temp_file_then_rename_leaving_no_temp_files() {
        let dir = ScratchDir::new("atomic");
        let path = dir.path().join(FILE_NAME);

        let mut store = Store::open(dir.path());
        store.set_quiet_launch(false).unwrap();

        #[cfg(unix)]
        let first_inode = {
            use std::os::unix::fs::MetadataExt;
            fs::metadata(&path).unwrap().ino()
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

        let entries: Vec<_> = fs::read_dir(dir.path())
            .unwrap()
            .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
            .collect();
        assert_eq!(entries, vec![FILE_NAME.to_string()]);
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
}
