/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One atomic record per file. A short JSON header on the first line keeps
//! the name, folder, version and trash state with the payload it describes.
//! Listing reads only headers. Labels never become path components.
use super::{Store, Value, bad, id, io, json, now, valid_id};
use crate::{notes_image, storage};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::fs::{self, File, OpenOptions};
use std::io::{BufRead, BufReader, Read};
use std::path::Path;

pub(super) const FILE_BYTES: usize = 2 * 1024 * 1024;
const TOTAL_BYTES: usize = 32 * 1024 * 1024;
const FILES: usize = 128;
const HEADER: usize = 32 * 1024;
const ROOT: &str = "Lab/Files";
pub(super) const EXTENSIONS: [&str; 13] = [
    "txt", "md", "markdown", "rst", "log", "csv", "tsv", "json", "jpg", "jpeg", "png", "webp", "gif",
];

fn damaged() -> io::Error {
    bad("This workspace file is damaged. The original has been left in place.")
}
fn stale() -> io::Error {
    bad("The file changed in another tab. Reopen it or save a copy.")
}
fn unreadable() -> io::Error {
    bad("This workspace file can’t be read.")
}

pub(super) fn clean(name: &str, limit: usize) -> bool {
    !name.is_empty()
        && name.trim() == name
        && name.encode_utf16().count() <= limit
        && !name.starts_with('.')
        && !name.ends_with('.')
        && !name.contains(['/', '\\', ':'])
        && !name.chars().any(|c| {
            c.is_control() || matches!(c,'\u{202a}'..='\u{202e}'|'\u{2066}'..='\u{2069}'|'\u{200b}'|'\u{feff}')
        })
}
fn extension(name: &str) -> io::Result<&'static str> {
    let ext = name.rsplit_once('.').map(|(_, e)| e).unwrap_or_default();
    EXTENSIONS
        .into_iter()
        .find(|e| e.eq_ignore_ascii_case(ext))
        .ok_or_else(|| bad("Use a text, Markdown, CSV, TSV, JSON, PNG, JPEG, GIF or WebP file."))
}

fn kind(ext: &str) -> &'static str {
    match ext {
        "jpeg" | "jpg" => "jpg",
        "png" => "png",
        "gif" => "gif",
        "webp" => "webp",
        "csv" => "csv",
        "tsv" => "tsv",
        "json" => "json",
        _ => "text",
    }
}

fn folder(value: &Value) -> io::Result<&str> {
    let v = value
        .get("folder")
        .map_or("Main", |f| f.as_str().unwrap_or_default())
        .trim();
    if !clean(v, 32) || ["all files", "trash"].iter().any(|s| s.eq_ignore_ascii_case(v)) {
        return Err(bad("Use a folder name up to 32 characters without slashes."));
    }
    Ok(v)
}

fn name(v: &str) -> io::Result<&str> {
    let v = v.trim();
    if !clean(v, 96) {
        return Err(bad("Use a file name up to 96 characters without slashes."));
    }
    extension(v)?;
    Ok(v)
}

fn text(bytes: &[u8]) -> io::Result<&str> {
    let invalid = || bad("Choose a UTF-8 text file without binary data.");
    let text = std::str::from_utf8(bytes).map_err(|_| invalid())?;
    if text.chars().any(|c| c.is_control() && !matches!(c, '\r' | '\n' | '\t')) {
        return Err(invalid());
    }
    Ok(text)
}

pub(super) fn safe_body(filename: &str, bytes: Vec<u8>) -> io::Result<Vec<u8>> {
    if bytes.len() > FILE_BYTES {
        return Err(bad("A workspace file can be up to 2 MiB."));
    }
    match kind(extension(name(filename)?)?) {
        "text" | "csv" | "tsv" | "json" => {
            text(&bytes)?;
            Ok(bytes)
        }
        format => {
            let (detected, cleaned) =
                notes_image::strip_with_limit(&bytes, FILE_BYTES).map_err(|_| bad("This image couldn’t be read."))?;
            if detected != format {
                return Err(bad("The file extension doesn’t match this image."));
            }
            Ok(cleaned)
        }
    }
}

fn digest(bytes: &[u8]) -> String {
    format!("{:x}", Sha256::digest(bytes))
}

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub(super) struct Entry {
    v: u8,
    pub id: String,
    pub rev: String,
    pub name: String,
    pub folder: String,
    pub size: usize,
    pub modified: u64,
    pub trashed: bool,
    hash: String,
    #[serde(default, skip_serializing_if = "Vec::is_empty")]
    pub pins: Vec<super::pins::Pin>,
}

impl Entry {
    fn validate(&self) -> io::Result<()> {
        if self.v != 1
            || !valid_id(&self.id)
            || !valid_id(&self.rev)
            || self.modified > 8_640_000_000_000_000
            || self.size > FILE_BYTES
            || !clean(&self.folder, 32)
            || name(&self.name).ok() != Some(&self.name)
            || self.hash.len() != 64
            || !self.hash.bytes().all(|c| c.is_ascii_hexdigit())
            || !super::pins::valid(&self.pins)
        {
            return Err(damaged());
        }
        Ok(())
    }
    pub fn format(&self) -> &'static str {
        kind(extension(&self.name).unwrap_or_default())
    }
    pub fn is_image(&self) -> bool {
        matches!(self.format(), "jpg" | "png" | "webp" | "gif")
    }
    pub fn summary(&self) -> Value {
        json!({"id":self.id,"rev":self.rev,"name":self.name,"folder":self.folder,"size":self.size,
            "modified":self.modified,"trashed":self.trashed,"kind":self.format(),"image":self.is_image(),"pinned":self.pins.len()})
    }
    pub fn check(&self, data: &Value) -> io::Result<()> {
        if self.id != data["id"] || self.rev != data["rev"] {
            return Err(stale());
        }
        Ok(())
    }
    fn path(&self) -> String {
        format!("{ROOT}/{}.epochfile", self.id)
    }
    fn legacy_path(&self) -> String {
        format!("{ROOT}/{}.dotfile", self.id)
    }
    pub(super) fn write(&mut self, store: &Store, bytes: &[u8]) -> io::Result<()> {
        self.modified = now();
        self.rev = id();
        self.size = bytes.len();
        self.hash = digest(bytes);
        self.validate()?;
        let mut out = serde_json::to_vec(&self)?;
        if out.len() >= HEADER {
            return Err(damaged());
        }
        out.push(b'\n');
        out.extend_from_slice(bytes);
        store
            .write_bytes_no_backup(&self.path(), &out)
            .map_err(|_| bad("Couldn’t save this workspace file. Check available disk space and reopen Files."))?;
        let _ = store.remove(&self.legacy_path());
        Ok(())
    }

    fn header(store: &Store, key: &str) -> io::Result<(Self, BufReader<File>)> {
        if !valid_id(key) {
            return Err(damaged());
        }
        let epoch_path = store
            .resolve(&format!("{ROOT}/{key}.epochfile"))
            .map_err(|_| unreadable())?;
        let path = if epoch_path.try_exists().map_err(|_| unreadable())? {
            epoch_path
        } else {
            store
                .resolve(&format!("{ROOT}/{key}.dotfile"))
                .map_err(|_| unreadable())?
        };
        let mut opts = OpenOptions::new();
        opts.read(true);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            opts.custom_flags(libc::O_NONBLOCK | libc::O_NOFOLLOW);
        }
        let file = opts.open(path).map_err(|_| unreadable())?;
        let meta = file.metadata().map_err(|_| unreadable())?;
        if !meta.is_file() || meta.len() > (FILE_BYTES + HEADER) as u64 {
            return Err(damaged());
        }
        #[cfg(unix)]
        {
            use std::os::unix::fs::MetadataExt;
            if meta.nlink() != 1 {
                return Err(unreadable());
            }
        }
        let mut reader = BufReader::with_capacity(512, file);
        let mut raw = Vec::new();
        reader
            .by_ref()
            .take(HEADER as u64)
            .read_until(b'\n', &mut raw)
            .map_err(|_| unreadable())?;
        if raw.last() != Some(&b'\n') {
            return Err(damaged());
        }
        let entry: Entry = serde_json::from_slice(&raw).map_err(|_| damaged())?;
        entry.validate()?;
        if entry.id != key || meta.len() != (raw.len() + entry.size) as u64 {
            return Err(damaged());
        }
        Ok((entry, reader))
    }
    pub fn bytes(&self, store: &Store) -> io::Result<Vec<u8>> {
        let (entry, reader) = Self::header(store, &self.id)?;
        if self.rev != entry.rev || self.hash != entry.hash || self.trashed != entry.trashed {
            return Err(stale());
        }
        let mut data = Vec::with_capacity(entry.size);
        reader
            .take(entry.size as u64 + 1)
            .read_to_end(&mut data)
            .map_err(|_| unreadable())?;
        if entry.size != data.len() || digest(&data) != entry.hash {
            return Err(damaged());
        }
        Ok(data)
    }
}

pub(super) struct Catalog {
    pub items: Vec<Entry>,
    damaged: usize,
    bytes: usize,
}

impl Catalog {
    // Sorting, filtering and paging must not open unrelated files.
    pub fn single(store: &Store, key: &str) -> io::Result<Self> {
        let (entry, _) = Entry::header(store, key)?;
        Ok(Self {
            bytes: entry.size,
            items: vec![entry],
            damaged: 0,
        })
    }

    pub fn read(store: &Store) -> io::Result<Self> {
        let mut catalog = Self {
            items: Vec::new(),
            damaged: 0,
            bytes: 0,
        };
        let path = store.resolve(ROOT).map_err(|_| unreadable())?;
        let dir = match fs::read_dir(path) {
            Ok(dir) => dir,
            Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(catalog),
            Err(_) => return Err(unreadable()),
        };
        let mut seen = std::collections::HashSet::new();
        for (index, entry) in dir.enumerate() {
            if index >= FILES * 2 {
                return Err(bad("This workspace contains too many entries."));
            }
            let file = entry.map_err(|_| unreadable())?.file_name();
            if let Some(key) = file
                .to_str()
                .and_then(|n| n.strip_suffix(".epochfile").or_else(|| n.strip_suffix(".dotfile")))
            {
                if !seen.insert(key.to_owned()) {
                    continue;
                }
                if let Ok((entry, _)) = Entry::header(store, key) {
                    catalog.bytes += entry.size;
                    catalog.items.push(entry);
                } else {
                    catalog.damaged += 1;
                }
            }
        }
        catalog
            .items
            .sort_by(|a, b| b.modified.cmp(&a.modified).then_with(|| a.name.cmp(&b.name)));
        Ok(catalog)
    }
    pub fn list(&self) -> Value {
        json!({"ok":true,"files":self.items.iter().map(Entry::summary).collect::<Vec<_>>(),
            "limit":TOTAL_BYTES,"maxFile":FILE_BYTES,"bytes":self.bytes,"unreadable":self.damaged})
    }
    pub fn get(&self, data: &Value) -> io::Result<&Entry> {
        let item = self.find(data["id"].as_str().ok_or_else(stale)?)?;
        item.check(data)?;
        Ok(item)
    }
    pub fn find(&self, key: &str) -> io::Result<&Entry> {
        self.items.iter().find(|r| r.id == key).ok_or_else(stale)
    }
    fn room(&self, item: &Entry, before: usize, after: usize) -> io::Result<()> {
        if self.bytes.saturating_sub(before) + after > TOTAL_BYTES {
            return Err(bad("Files has reached 32 MiB. Empty unwanted items in Trash first."));
        }
        if self.items.iter().any(|other| {
            !other.trashed
                && other.id != item.id
                && other.folder.to_lowercase() == item.folder.to_lowercase()
                && other.name.to_lowercase() == item.name.to_lowercase()
        }) {
            return Err(bad("A file with this name already exists here."));
        }
        Ok(())
    }
    pub fn create(&self, store: &Store, filename: &str, fields: &Value, bytes: Vec<u8>) -> io::Result<Entry> {
        if self.items.len() + self.damaged >= FILES {
            return Err(bad("Keep up to 128 files, including Trash."));
        }
        let filename = name(filename)?;
        let bytes = safe_body(filename, bytes)?;
        let mut item = Entry {
            v: 1,
            id: id(),
            name: filename.into(),
            folder: folder(fields)?.into(),
            rev: String::new(),
            hash: String::new(),
            size: 0,
            modified: 0,
            trashed: false,
            pins: Vec::new(),
        };
        self.room(&item, 0, bytes.len())?;
        item.write(store, &bytes)?;
        Ok(item)
    }
    pub fn import(&self, store: &Store, data: &Value) -> io::Result<Entry> {
        let path = Path::new(data["path"].as_str().ok_or_else(unreadable)?);
        if !path.is_absolute() {
            return Err(unreadable());
        }
        let filename = path.file_name().and_then(|n| n.to_str()).ok_or_else(unreadable)?;
        name(filename)?;
        let bytes = storage::read_file(path, FILE_BYTES)
            .ok()
            .flatten()
            .ok_or_else(|| bad("Choose a regular file up to 2 MiB."))?;
        self.create(store, filename, data, bytes)
    }

    pub fn change(&self, store: &Store, action: &str, data: &Value) -> io::Result<Option<Entry>> {
        let previous = self.get(data)?;
        let mut item = previous.clone();
        let mut bytes = previous.bytes(store)?;
        match action {
            "save" if !item.trashed && !item.is_image() => {
                bytes = safe_body(&item.name, data["text"].as_str().ok_or_else(stale)?.as_bytes().to_vec())?;
            }
            "rename" if !item.trashed => {
                let filename = name(data["name"].as_str().ok_or_else(stale)?)?;
                let format = kind(extension(filename)?);
                if (item.is_image() || matches!(format, "jpg" | "png" | "gif" | "webp")) && format != item.format() {
                    return Err(bad("Keep the original image format."));
                }
                item.name = filename.into();
                item.folder = folder(data)?.into();
            }
            "trash" if !item.trashed => item.trashed = true,
            "restore" if item.trashed => item.trashed = false,
            "erase" if item.trashed && data["confirm"] == item.name => {
                store
                    .remove(&item.path())
                    .and_then(|()| store.remove(&item.legacy_path()))
                    .map_err(|_| bad("Couldn’t remove this file."))?;
                return Ok(None);
            }
            _ => return Err(stale()),
        }
        if !item.trashed {
            self.room(&item, previous.size, bytes.len())?;
        }
        if action == "save" || item.format() != previous.format() {
            super::pins::update(&mut item, &bytes);
        }
        item.write(store, &bytes)?;
        Ok(Some(item))
    }
}
