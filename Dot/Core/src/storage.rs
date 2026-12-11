/*
 * Copyright (c) 2026-present, the Dot developers.
 */

//! Atomic file storage under the profile's data directory.
//!
//! Writes go to a sibling temporary file with owner-only permissions (`0600` on Unix), are fsynced,
//! optionally rotate rolling backups (`.bak.1` .. `.bak.N`), and are renamed into place. A file that
//! fails to parse is quarantined to `<name>.bad` (without overwriting an earlier `.bad` copy) so
//! callers get an empty store and can save cleanly.

use std::ffi::OsString;
use std::fs::{self, OpenOptions};
use std::io::{self, Write};
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

use serde_json::Value;

pub const DEFAULT_MAX_BACKUPS: usize = 3;

static TEMP_COUNTER: AtomicU64 = AtomicU64::new(0);

#[derive(Debug, Clone)]
pub struct Store {
    root: PathBuf,
    max_backups: usize,
}

impl Store {
    pub fn new(root: impl Into<PathBuf>) -> Self {
        Self::with_max_backups(root, DEFAULT_MAX_BACKUPS)
    }

    pub fn with_max_backups(root: impl Into<PathBuf>, max_backups: usize) -> Self {
        Self {
            root: root.into(),
            max_backups,
        }
    }

    pub fn root(&self) -> &Path {
        &self.root
    }

    pub fn max_backups(&self) -> usize {
        self.max_backups
    }

    /// Resolves a relative path inside the profile data directory, rejecting absolute or escaping paths.
    pub fn resolve(&self, relative: &str) -> io::Result<PathBuf> {
        let rel = Path::new(relative);
        if relative.is_empty() || rel.is_absolute() {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "storage path must be non-empty and relative",
            ));
        }

        let mut resolved = self.root.clone();
        let mut saw_normal = false;
        for component in rel.components() {
            match component {
                Component::Normal(part) => {
                    resolved.push(part);
                    saw_normal = true;
                }
                Component::CurDir => {}
                Component::ParentDir | Component::RootDir | Component::Prefix(_) => {
                    return Err(io::Error::new(
                        io::ErrorKind::InvalidInput,
                        "storage path must stay inside the profile data directory",
                    ));
                }
            }
        }
        if !saw_normal {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "storage path must name a file",
            ));
        }
        Ok(resolved)
    }

    /// Reads and parses a JSON file. Missing files return `Ok(None)`. Files that fail to parse as
    /// JSON are quarantined to `<name>.bad` and return `Ok(None)`. Other I/O errors are returned
    /// without modifying or moving the file.
    pub fn read_json(&self, relative: &str) -> io::Result<Option<Value>> {
        self.read_json_with(relative, Some)
    }

    /// Reads, parses, and validates a JSON file. If JSON parsing fails or `parse` returns `None`,
    /// the file is quarantined to `<name>.bad` and `Ok(None)` is returned.
    pub fn read_json_with<T>(
        &self,
        relative: &str,
        parse: impl FnOnce(Value) -> Option<T>,
    ) -> io::Result<Option<T>> {
        let path = self.resolve(relative)?;
        let bytes = match fs::read(&path) {
            Ok(bytes) => bytes,
            Err(err) if err.kind() == io::ErrorKind::NotFound => return Ok(None),
            Err(err) => return Err(err),
        };

        if let Ok(value) = serde_json::from_slice::<Value>(&bytes)
            && let Some(parsed) = parse(value)
        {
            return Ok(Some(parsed));
        }

        let _ = quarantine_path(&path);
        Ok(None)
    }

    /// Pretty-prints `value` with a trailing newline and writes it atomically with rolling backups.
    pub fn write_json(&self, relative: &str, value: &Value) -> io::Result<()> {
        let mut bytes = serde_json::to_vec_pretty(value).map_err(io::Error::other)?;
        bytes.push(b'\n');
        self.write_bytes(relative, &bytes)
    }

    /// Atomically writes `bytes` with owner-only permissions (`0600` on Unix), fsync, and rolling backups.
    pub fn write_bytes(&self, relative: &str, bytes: &[u8]) -> io::Result<()> {
        let path = self.resolve(relative)?;
        write_atomic(&path, bytes, self.max_backups)
    }

    /// Atomically writes `bytes` with owner-only permissions (`0600` on Unix) and fsync, without backups.
    pub fn write_bytes_no_backup(&self, relative: &str, bytes: &[u8]) -> io::Result<()> {
        let path = self.resolve(relative)?;
        write_atomic(&path, bytes, 0)
    }

    /// Moves a corrupt file aside to `<name>.bad` without overwriting an earlier `.bad` file.
    pub fn quarantine(&self, relative: &str) -> io::Result<Option<PathBuf>> {
        let path = self.resolve(relative)?;
        quarantine_path(&path)
    }

    /// Removes a file inside the store if it exists.
    pub fn remove(&self, relative: &str) -> io::Result<()> {
        let path = self.resolve(relative)?;
        match fs::remove_file(&path) {
            Ok(()) => Ok(()),
            Err(err) if err.kind() == io::ErrorKind::NotFound => Ok(()),
            Err(err) => Err(err),
        }
    }
}

fn ensure_private_dir(dir: &Path) -> io::Result<()> {
    #[cfg(unix)]
    {
        use std::os::unix::fs::DirBuilderExt;
        fs::DirBuilder::new().recursive(true).mode(0o700).create(dir)
    }
    #[cfg(not(unix))]
    {
        fs::create_dir_all(dir)
    }
}

fn open_private_temp(temp_path: &Path) -> io::Result<fs::File> {
    let mut opts = OpenOptions::new();
    opts.write(true).create_new(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        opts.mode(0o600);
    }
    opts.open(temp_path)
}

fn sibling_name(path: &Path, suffix: &str) -> io::Result<PathBuf> {
    let file_name = path
        .file_name()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "storage path has no file name"))?;
    let mut name = OsString::from(file_name);
    name.push(suffix);
    Ok(path.with_file_name(name))
}

fn temp_path_for(path: &Path) -> io::Result<PathBuf> {
    let parent = path
        .parent()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "storage path has no parent"))?;
    let file_name = path
        .file_name()
        .and_then(|s| s.to_str())
        .unwrap_or("dot-file");
    let pid = std::process::id();
    let seq = TEMP_COUNTER.fetch_add(1, Ordering::Relaxed);
    Ok(parent.join(format!(".{file_name}.{pid}.{seq}.tmp")))
}

fn write_and_sync_temp(path: &Path, bytes: &[u8]) -> io::Result<PathBuf> {
    let parent = path
        .parent()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "storage path has no parent"))?;
    ensure_private_dir(parent)?;

    let temp_path = temp_path_for(path)?;
    let write_result = (|| -> io::Result<()> {
        let mut file = open_private_temp(&temp_path)?;
        file.write_all(bytes)?;
        file.sync_all()?;
        Ok(())
    })();

    if let Err(err) = write_result {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    Ok(temp_path)
}

fn rotate_backups(path: &Path, max_backups: usize) -> io::Result<()> {
    if max_backups == 0 {
        return Ok(());
    }
    let existing = match fs::read(path) {
        Ok(bytes) => bytes,
        Err(err) if err.kind() == io::ErrorKind::NotFound => return Ok(()),
        Err(err) => return Err(err),
    };

    for idx in (2..=max_backups).rev() {
        let src = sibling_name(path, &format!(".bak.{}", idx - 1))?;
        let dst = sibling_name(path, &format!(".bak.{idx}"))?;
        if src.exists() {
            fs::rename(&src, &dst)?;
        }
    }

    let first_backup = sibling_name(path, ".bak.1")?;
    let backup_tmp = write_and_sync_temp(&first_backup, &existing)?;
    if let Err(err) = fs::rename(&backup_tmp, &first_backup) {
        let _ = fs::remove_file(&backup_tmp);
        return Err(err);
    }

    Ok(())
}

fn write_atomic(path: &Path, bytes: &[u8], max_backups: usize) -> io::Result<()> {
    // Write and fsync the new payload first so disk errors leave existing file and backups untouched.
    let temp_path = write_and_sync_temp(path, bytes)?;

    if let Err(err) = rotate_backups(path, max_backups) {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    if let Err(err) = fs::rename(&temp_path, path) {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    Ok(())
}

fn quarantine_path(path: &Path) -> io::Result<Option<PathBuf>> {
    if !path.exists() {
        return Ok(None);
    }
    let base = sibling_name(path, ".bad")?;
    let target = if !base.exists() {
        base
    } else {
        let mut n: u64 = 1;
        loop {
            let candidate = sibling_name(path, &format!(".bad.{n}"))?;
            if !candidate.exists() {
                break candidate;
            }
            n += 1;
        }
    };
    fs::rename(path, &target)?;
    Ok(Some(target))
}

#[cfg(test)]
mod tests {
    use super::*;

    static DIR_COUNTER: AtomicU64 = AtomicU64::new(0);

    struct ScratchDir(PathBuf);

    impl ScratchDir {
        fn new(label: &str) -> Self {
            let n = DIR_COUNTER.fetch_add(1, Ordering::Relaxed);
            let path = std::env::temp_dir().join(format!(
                "dot-core-storage-{label}-{}-{n}",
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
    fn atomic_write_replaces_inode_sets_owner_only_permissions_and_leaves_no_temp_files() {
        let dir = ScratchDir::new("atomic");
        let store = Store::new(dir.path());
        let file = dir.path().join("notes.json");

        store.write_bytes("notes.json", b"{\"v\":1}\n").unwrap();
        assert_eq!(fs::read_to_string(&file).unwrap(), "{\"v\":1}\n");

        #[cfg(unix)]
        let first_inode = {
            use std::os::unix::fs::{MetadataExt, PermissionsExt};
            let meta = fs::metadata(&file).unwrap();
            assert_eq!(meta.permissions().mode() & 0o777, 0o600);
            meta.ino()
        };

        store.write_bytes("notes.json", b"{\"v\":2}\n").unwrap();
        assert_eq!(fs::read_to_string(&file).unwrap(), "{\"v\":2}\n");

        #[cfg(unix)]
        {
            use std::os::unix::fs::{MetadataExt, PermissionsExt};
            let meta = fs::metadata(&file).unwrap();
            assert_eq!(meta.permissions().mode() & 0o777, 0o600);
            assert_ne!(meta.ino(), first_inode);

            let bak_meta = fs::metadata(dir.path().join("notes.json.bak.1")).unwrap();
            assert_eq!(bak_meta.permissions().mode() & 0o777, 0o600);
        }

        for entry in fs::read_dir(dir.path()).unwrap() {
            let name = entry.unwrap().file_name().to_string_lossy().into_owned();
            assert!(!name.ends_with(".tmp"), "unexpected leftover temp file: {name}");
        }
    }

    #[test]
    fn rolling_backups_keep_only_the_last_n_versions() {
        let dir = ScratchDir::new("backups");
        let store = Store::with_max_backups(dir.path(), 3);

        for version in 1..=5 {
            store
                .write_json("data.json", &serde_json::json!({ "version": version }))
                .unwrap();
        }

        let read_ver = |name: &str| -> i64 {
            let v: Value = serde_json::from_slice(&fs::read(dir.path().join(name)).unwrap()).unwrap();
            v["version"].as_i64().unwrap()
        };

        assert_eq!(read_ver("data.json"), 5);
        assert_eq!(read_ver("data.json.bak.1"), 4);
        assert_eq!(read_ver("data.json.bak.2"), 3);
        assert_eq!(read_ver("data.json.bak.3"), 2);
        assert!(!dir.path().join("data.json.bak.4").exists());
    }

    #[test]
    fn corrupt_json_is_quarantined_to_bad_without_overwriting_earlier_bad_files() {
        let dir = ScratchDir::new("quarantine");
        let store = Store::new(dir.path());
        let path = dir.path().join("state.json");

        fs::write(&path, "{broken-first").unwrap();
        assert_eq!(store.read_json("state.json").unwrap(), None);
        assert!(!path.exists());
        assert_eq!(
            fs::read_to_string(dir.path().join("state.json.bad")).unwrap(),
            "{broken-first"
        );

        // Second corrupt file does not overwrite the earlier .bad file.
        fs::write(&path, "{broken-second").unwrap();
        assert_eq!(store.read_json("state.json").unwrap(), None);
        assert!(!path.exists());
        assert_eq!(
            fs::read_to_string(dir.path().join("state.json.bad")).unwrap(),
            "{broken-first"
        );
        assert_eq!(
            fs::read_to_string(dir.path().join("state.json.bad.1")).unwrap(),
            "{broken-second"
        );

        // A clean write afterwards succeeds normally.
        store
            .write_json("state.json", &serde_json::json!({ "ok": true }))
            .unwrap();
        assert_eq!(
            store.read_json("state.json").unwrap(),
            Some(serde_json::json!({ "ok": true }))
        );
    }

    #[test]
    fn wrong_json_shape_is_quarantined_by_read_json_with() {
        let dir = ScratchDir::new("shape");
        let store = Store::new(dir.path());
        fs::write(dir.path().join("obj.json"), "[1, 2, 3]").unwrap();

        let result = store
            .read_json_with("obj.json", |v| match v {
                Value::Object(map) => Some(map),
                _ => None,
            })
            .unwrap();
        assert!(result.is_none());
        assert!(!dir.path().join("obj.json").exists());
        assert_eq!(
            fs::read_to_string(dir.path().join("obj.json.bad")).unwrap(),
            "[1, 2, 3]"
        );
    }

    #[test]
    fn nested_paths_work_and_path_traversal_is_rejected() {
        let dir = ScratchDir::new("nested");
        let store = Store::new(dir.path());

        store
            .write_json("docs/folders.json", &serde_json::json!({ "folders": [] }))
            .unwrap();
        assert_eq!(
            store.read_json("docs/folders.json").unwrap(),
            Some(serde_json::json!({ "folders": [] }))
        );

        assert!(store.resolve("").is_err());
        assert!(store.resolve("../escape.json").is_err());
        assert!(store.resolve("docs/../../escape.json").is_err());
        assert!(store.resolve("/etc/passwd").is_err());
    }

    #[test]
    fn write_bytes_no_backup_skips_backup_files() {
        let dir = ScratchDir::new("nobak");
        let store = Store::new(dir.path());

        store.write_bytes_no_backup("blob.bin", b"one").unwrap();
        store.write_bytes_no_backup("blob.bin", b"two").unwrap();
        assert_eq!(fs::read(dir.path().join("blob.bin")).unwrap(), b"two");
        assert!(!dir.path().join("blob.bin.bak.1").exists());
    }
}
