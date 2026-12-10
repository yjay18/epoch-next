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

pub const FILE_NAME: &str = "dot-settings.json";

static TEMP_COUNTER: AtomicU64 = AtomicU64::new(0);

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Settings {
    pub quiet_launch: bool,
}

impl Default for Settings {
    fn default() -> Self {
        Self { quiet_launch: true }
    }
}

impl Settings {
    fn from_map(map: &Map<String, Value>) -> Self {
        let defaults = Self::default();
        Self {
            quiet_launch: map
                .get("quiet_launch")
                .and_then(Value::as_bool)
                .unwrap_or(defaults.quiet_launch),
        }
    }

    fn to_json_value(&self) -> Value {
        let mut map = Map::new();
        map.insert("quiet_launch".into(), Value::Bool(self.quiet_launch));
        Value::Object(map)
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

    pub fn snapshot_json(&self) -> String {
        self.settings.to_json_value().to_string()
    }

    pub fn apply_json(&mut self, data: &str) -> io::Result<()> {
        let Ok(Value::Object(updates)) = serde_json::from_str::<Value>(data) else {
            return Ok(());
        };
        let mut changed = false;
        if let Some(value) = updates.get("quiet_launch").and_then(Value::as_bool) {
            self.settings.quiet_launch = value;
            self.raw.insert("quiet_launch".into(), Value::Bool(value));
            changed = true;
        }
        if changed {
            self.save()?;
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
}
