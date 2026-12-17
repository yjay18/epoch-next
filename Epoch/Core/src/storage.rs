/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Atomic file storage under the profile's data directory.
//!
//! Writes go to a sibling temporary file with owner-only permissions (`0600` on Unix), are fsynced,
//! optionally rotate rolling backups (`.bak.1` .. `.bak.N`), and are renamed into place. A file that
//! fails validation is quarantined to `<name>.bad` when replaced.

use std::ffi::OsString;
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::path::{Component, Path, PathBuf};
use std::sync::atomic::{AtomicU64, Ordering};

use serde_json::Value;

pub const DEFAULT_MAX_BACKUPS: usize = 3;

#[cfg(test)]
thread_local! {
    static DIRECTORY_SYNCS: std::cell::RefCell<Vec<PathBuf>> = Default::default();
    static FAIL_TEMP_WRITE: std::cell::Cell<bool> = Default::default();
    static FAIL_DIRECTORY_SYNC: std::cell::Cell<bool> = Default::default();
    static FAIL_QUARANTINE: std::cell::Cell<bool> = Default::default();
}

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

        // The application supplies the profile root. Check it and every store-relative component.
        let mut resolved = self.root.clone();
        checked_metadata(&resolved)?;
        let mut saw_normal = false;
        for component in rel.components() {
            match component {
                Component::Normal(part) => {
                    resolved.push(part);
                    checked_metadata(&resolved)?;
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

    /// Reads JSON without modifying the file. Missing or malformed files return `Ok(None)`.
    pub fn read_json(&self, relative: &str) -> io::Result<Option<Value>> {
        self.read_json_with(relative, Some)
    }

    /// Returns `Ok(None)` for missing files, malformed JSON, or values rejected by `parse`.
    pub fn read_json_with<T>(
        &self,
        relative: &str,
        parse: impl FnOnce(Value) -> Option<T>,
    ) -> io::Result<Option<T>> {
        let path = self.resolve(relative)?;
        let Some(bytes) = read_existing(&path)? else {
            return Ok(None);
        };

        if let Ok(value) = serde_json::from_slice::<Value>(&bytes)
            && let Some(parsed) = parse(value)
        {
            return Ok(Some(parsed));
        }

        Ok(None)
    }

    /// Pretty-prints `value` with a trailing newline and writes it atomically with rolling backups.
    pub fn write_json(&self, relative: &str, value: &Value) -> io::Result<()> {
        self.write_json_with(relative, value, |_| true)
    }

    pub(crate) fn write_json_with(
        &self,
        relative: &str,
        value: &Value,
        valid: impl FnOnce(Value) -> bool,
    ) -> io::Result<()> {
        let path = self.resolve(relative)?;
        let mut bytes = serde_json::to_vec_pretty(value).map_err(io::Error::other)?;
        bytes.push(b'\n');
        write_atomic(&path, &bytes, |path| {
            // The Rust state mutex serializes settings writes; readers never quarantine.
            if let Some(existing) = read_existing(path)? {
                if serde_json::from_slice(&existing).is_ok_and(valid) {
                    rotate_backups(path, self.max_backups, &existing)?;
                } else {
                    quarantine_path(path)?;
                }
            }
            Ok(())
        })
    }

    /// Atomically writes `bytes` with owner-only permissions (`0600` on Unix), fsync, and rolling backups.
    pub fn write_bytes(&self, relative: &str, bytes: &[u8]) -> io::Result<()> {
        let path = self.resolve(relative)?;
        write_atomic(&path, bytes, |path| {
            if self.max_backups > 0
                && let Some(existing) = read_existing(path)?
            {
                rotate_backups(path, self.max_backups, &existing)?;
            }
            Ok(())
        })
    }

    /// Atomically writes `bytes` with owner-only permissions (`0600` on Unix) and fsync, without backups.
    pub fn write_bytes_no_backup(&self, relative: &str, bytes: &[u8]) -> io::Result<()> {
        let path = self.resolve(relative)?;
        write_atomic(&path, bytes, |_| Ok(()))
    }

    /// Moves a corrupt file aside to `<name>.bad` without overwriting an earlier `.bad` file.
    pub fn quarantine(&self, relative: &str) -> io::Result<Option<PathBuf>> {
        let path = self.resolve(relative)?;
        let target = quarantine_path(&path)?;
        if target.is_some() {
            fs::remove_file(&path)?;
            sync_directory(path.parent().unwrap())?;
        }
        Ok(target)
    }

    /// Removes a file inside the store if it exists.
    pub fn remove(&self, relative: &str) -> io::Result<()> {
        let path = self.resolve(relative)?;
        match fs::remove_file(&path) {
            Ok(()) => sync_directory(path.parent().unwrap()),
            Err(err) if err.kind() == io::ErrorKind::NotFound => Ok(()),
            Err(err) => Err(err),
        }
    }
}

fn checked_metadata(path: &Path) -> io::Result<Option<fs::Metadata>> {
    match fs::symlink_metadata(path) {
        Ok(metadata) if metadata.is_symlink() => Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "storage path contains a symbolic link",
        )),
        Ok(metadata) => Ok(Some(metadata)),
        Err(err) if err.kind() == io::ErrorKind::NotFound => Ok(None),
        Err(err) => Err(err),
    }
}

fn sync_directory(path: &Path) -> io::Result<()> {
    #[cfg(test)]
    {
        DIRECTORY_SYNCS.with_borrow_mut(|paths| paths.push(path.to_owned()));
        if FAIL_DIRECTORY_SYNC.get() {
            return Err(io::Error::other("injected directory sync failure"));
        }
    }
    fs::File::open(if path.as_os_str().is_empty() {
        Path::new(".")
    } else {
        path
    })?
    .sync_all()
}

fn ensure_private_dir(dir: &Path) -> io::Result<()> {
    if dir.as_os_str().is_empty() || dir.is_dir() {
        return Ok(());
    }

    let parent = dir
        .parent()
        .ok_or_else(|| io::Error::other("storage directory has no parent"))?;
    ensure_private_dir(parent)?;
    let mut builder = fs::DirBuilder::new();
    #[cfg(unix)]
    {
        use std::os::unix::fs::DirBuilderExt;
        builder.mode(0o700);
    }
    match builder.create(dir) {
        Ok(()) => sync_directory(parent),
        Err(err) if err.kind() == io::ErrorKind::AlreadyExists && dir.is_dir() => Ok(()),
        Err(err) => Err(err),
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
        .unwrap_or("epoch-file");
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
    let mut file = open_private_temp(&temp_path)?;
    let write_result = (|| -> io::Result<()> {
        #[cfg(test)]
        if FAIL_TEMP_WRITE.get() {
            file.write_all(&bytes[..bytes.len() / 2])?;
            return Err(io::Error::from_raw_os_error(libc::ENOSPC));
        }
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

pub(crate) fn read_bytes(store: &Store, relative: &str, max: usize) -> io::Result<Option<Vec<u8>>> {
    read_file(&store.resolve(relative)?, max)
}

/// Read an explicitly chosen file, refusing symlinks, pipes, devices,
/// oversized inputs and files that expand beyond the limit during a read.
pub(crate) fn read_file(path: &Path, max: usize) -> io::Result<Option<Vec<u8>>> {
    let mut options = std::fs::File::options();
    options.read(true);
    #[cfg(unix)]
    {
        use std::os::unix::fs::OpenOptionsExt;
        options.custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
    }
    let file = match options.open(path) {
        Ok(f) => f,
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(e),
    };
    let meta = file.metadata()?;
    if !meta.is_file() || meta.len() > max as u64 {
        return Err(io::Error::other("The file is too large or unreadable"));
    }
    let mut bytes = Vec::with_capacity(meta.len() as usize);
    file.take(max as u64 + 1).read_to_end(&mut bytes)?;
    if bytes.len() > max {
        return Err(io::Error::other("The file changed while reading"));
    }
    Ok(Some(bytes))
}

fn read_existing(path: &Path) -> io::Result<Option<Vec<u8>>> {
    match fs::read(path) {
        Ok(bytes) => Ok(Some(bytes)),
        Err(err) if err.kind() == io::ErrorKind::NotFound => Ok(None),
        Err(err) => Err(err),
    }
}

fn rotate_backups(path: &Path, max_backups: usize, existing: &[u8]) -> io::Result<()> {
    if max_backups == 0 {
        return Ok(());
    }

    let first_backup = sibling_name(path, ".bak.1")?;
    let backup_tmp = write_and_sync_temp(&first_backup, existing)?;
    let result = (|| {
        for idx in (2..=max_backups).rev() {
            let src = sibling_name(path, &format!(".bak.{}", idx - 1))?;
            let dst = sibling_name(path, &format!(".bak.{idx}"))?;
            if checked_metadata(&src)?.is_some() {
                fs::rename(&src, &dst)?;
            }
        }
        fs::rename(&backup_tmp, &first_backup)
    })();
    if result.is_err() {
        let _ = fs::remove_file(&backup_tmp);
    }
    result
}

// Native profile files have a complete, caller-owned path and no rolling backups.
pub(crate) fn write_preferences(path: &Path, bytes: &[u8]) -> io::Result<()> {
    write_atomic(path, bytes, |_| Ok(()))
}

fn write_atomic(path: &Path, bytes: &[u8], prepare_replace: impl FnOnce(&Path) -> io::Result<()>) -> io::Result<()> {
    let temp_path = write_and_sync_temp(path, bytes)?;
    if let Err(err) = prepare_replace(path).and_then(|()| fs::rename(&temp_path, path)) {
        let _ = fs::remove_file(&temp_path);
        return Err(err);
    }

    sync_directory(path.parent().unwrap())
}

fn quarantine_path(path: &Path) -> io::Result<Option<PathBuf>> {
    #[cfg(test)]
    if FAIL_QUARANTINE.get() {
        return Err(io::Error::other("injected quarantine failure"));
    }
    if checked_metadata(path)?.is_none() {
        return Ok(None);
    }
    for index in 0u64.. {
        let suffix = if index == 0 {
            ".bad".to_owned()
        } else {
            format!(".bad.{index}")
        };
        let target = sibling_name(path, &suffix)?;
        // Preserve the original until the replacement rename succeeds.
        match fs::hard_link(path, &target) {
            Ok(()) => return Ok(Some(target)),
            Err(err) if err.kind() == io::ErrorKind::AlreadyExists => continue,
            Err(err) => return Err(err),
        }
    }
    unreachable!()
}

impl Store {
    /// Publish an imported file only if no writer has claimed its destination.
    // One writer per destination. A process exit releases the lock, so the next
    // import can reclaim staging even if publication succeeded before exit.
    pub(crate) fn begin_import(&self) -> io::Result<fs::File> {
        let path = self.resolve(".electron-import.lock")?;
        let mut options = OpenOptions::new();
        options.create(true).write(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600).custom_flags(libc::O_NOFOLLOW);
        }
        let lock = options.open(path)?;
        lock.try_lock().map_err(|_| io::Error::other("Another import is running"))?;
        match fs::remove_file(self.resolve(".electron-import.tmp")?) {
            Err(err) if err.kind() != io::ErrorKind::NotFound => return Err(err),
            _ => {}
        }
        Ok(lock)
    }

    pub(crate) fn import_file(&self, relative: &str, mut input: impl io::Read) -> io::Result<bool> {
        let path = self.resolve(relative)?;
        let parent = path.parent().unwrap();
        ensure_private_dir(parent)?;
        let temp = self.resolve(".electron-import.tmp")?;
        let mut output = open_private_temp(&temp)?;
        let result = (|| {
            io::copy(&mut input, &mut output)?;
            output.sync_all()?;
            match fs::hard_link(&temp, &path) {
                Ok(()) => {
                    sync_directory(parent)?;
                    Ok(true)
                }
                Err(error) if error.kind() == io::ErrorKind::AlreadyExists => Ok(false),
                Err(error) => Err(error),
            }
        })();
        let _ = fs::remove_file(temp);
        result
    }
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
                "epoch-core-storage-{label}-{}-{n}",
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
    fn preferences_survive_short_writes_and_interrupted_replacement() {
        let dir = ScratchDir::new("preferences");
        let file = dir.path().join("Settings.json");
        let original = br#"{"search":"old"}"#;
        let next = br#"{"search":"new"}"#;
        write_preferences(&file, original).unwrap();
        FAIL_TEMP_WRITE.set(true);
        let result = write_preferences(&file, next);
        FAIL_TEMP_WRITE.set(false);
        assert_eq!(result.unwrap_err().raw_os_error(), Some(libc::ENOSPC));
        assert_eq!(fs::read(&file).unwrap(), original);
        assert_eq!(fs::read_dir(dir.path()).unwrap().count(), 1);

        // A crash between sync and rename can leave a sibling. Reopening must
        // still read the old file, and the next save must use a fresh sibling.
        let abandoned = write_and_sync_temp(&file, next).unwrap();
        assert_eq!(fs::read(&file).unwrap(), original);
        write_preferences(&file, next).unwrap();
        assert_eq!(fs::read(&file).unwrap(), next);
        assert!(abandoned.exists());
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
        assert!(path.exists());
        store.write_json("state.json", &Value::Null).unwrap();
        assert_eq!(
            fs::read_to_string(dir.path().join("state.json.bad")).unwrap(),
            "{broken-first"
        );

        // Second corrupt file does not overwrite the earlier .bad file.
        fs::write(&path, "{broken-second").unwrap();
        assert_eq!(store.read_json("state.json").unwrap(), None);
        assert!(path.exists());
        store.write_json("state.json", &Value::Null).unwrap();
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
    fn wrong_json_shape_is_quarantined_on_write() {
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
        assert!(dir.path().join("obj.json").exists());
        assert!(!dir.path().join("obj.json.bad").exists());
        store
            .write_json_with("obj.json", &serde_json::json!({}), |v| v.is_object())
            .unwrap();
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
    fn backup_temp_failure_preserves_all_backups() {
        let dir = ScratchDir::new("backup-failure");
        let primary = dir.path().join("x".repeat(249));
        fs::write(&primary, b"new backup").unwrap();
        for index in 1..=3 {
            fs::write(sibling_name(&primary, &format!(".bak.{index}")).unwrap(), [index]).unwrap();
        }

        // Backup names fit NAME_MAX, while the backup's temporary name does not.
        assert!(rotate_backups(&primary, 3, b"new backup").is_err());
        for index in 1..=3 {
            assert_eq!(
                fs::read(sibling_name(&primary, &format!(".bak.{index}")).unwrap()).unwrap(),
                [index]
            );
        }
    }

    #[cfg(unix)]
    #[test]
    fn symlinked_components_and_leaves_are_refused() {
        use std::os::unix::fs::symlink;
        let dir = ScratchDir::new("symlinks");
        let outside = ScratchDir::new("outside");
        fs::write(outside.path().join("data"), b"1").unwrap();
        symlink(outside.path(), dir.path().join("alias")).unwrap();
        symlink(outside.path().join("data"), dir.path().join("leaf")).unwrap();
        let store = Store::new(dir.path());
        for path in ["alias/data", "leaf"] {
            assert!(store.read_json(path).is_err());
            assert!(store.write_bytes_no_backup(path, b"2").is_err());
        }
        let linked_root = Store::new(dir.path().join("alias"));
        assert!(linked_root.read_json("data").is_err());
        assert!(linked_root.write_bytes("data", b"2").is_err());
        assert_eq!(fs::read(outside.path().join("data")).unwrap(), b"1");
    }

    #[test]
    fn quarantine_failure_is_returned_and_primary_is_preserved() {
        let dir = ScratchDir::new("quarantine-failure");
        let store = Store::new(dir.path());
        let path = dir.path().join("data");
        fs::write(&path, b"broken").unwrap();
        FAIL_QUARANTINE.set(true);
        assert!(store.read_json("data").unwrap().is_none());
        let result = store.write_json("data", &Value::Null);
        FAIL_QUARANTINE.set(false);
        assert_eq!(result.unwrap_err().to_string(), "injected quarantine failure");
        assert_eq!(fs::read(path).unwrap(), b"broken");
    }

    #[test]
    fn syncs_each_new_directory_entry_and_the_final_rename() {
        let dir = ScratchDir::new("directory-sync");
        let store = Store::new(dir.path());
        DIRECTORY_SYNCS.with_borrow_mut(Vec::clear);
        store.write_bytes_no_backup("one/two/data", b"value").unwrap();
        DIRECTORY_SYNCS.with_borrow(|paths| {
            assert_eq!(
                paths.as_slice(),
                [
                    dir.path().to_owned(),
                    dir.path().join("one"),
                    dir.path().join("one/two")
                ]
            );
        });
    }

    #[test]
    fn final_directory_sync_failure_is_returned() {
        let dir = ScratchDir::new("directory-sync-failure");
        let store = Store::new(dir.path());
        FAIL_DIRECTORY_SYNC.set(true);
        let result = store.write_bytes_no_backup("data", b"value");
        FAIL_DIRECTORY_SYNC.set(false);
        assert_eq!(result.unwrap_err().to_string(), "injected directory sync failure");
        assert_eq!(fs::read(dir.path().join("data")).unwrap(), b"value");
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
