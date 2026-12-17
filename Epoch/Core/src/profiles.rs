/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Metadata shared by regular, named Epoch Next instances. Browsing data is
//! owned by Ladybird's Profile. No folders are scanned, copied or removed.
//! Only the native chrome can bind a profile or request a launch.

#[cfg(test)]
mod tests;

use crate::storage::{Store, read_bytes};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::fs::{File, OpenOptions};
use std::io;
use std::path::Path;
use uuid::Uuid;

pub(crate) const COLORS: [&str; 7] = [
    "#ff6a2b", "#5aa9e6", "#7bc47f", "#c792ea", "#e6c35a", "#e06c75", "#ecebe6",
];
const LIMIT: usize = 32;
const MAX_SIZE: usize = 32 * 1024;
const LAST: &str = "recent";
const FILENAME: &str = "epoch-profiles.json";
const LEGACY_FILENAME: &str = "dot-profiles.json";

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Profile {
    id: String,
    name: String,
    color: String,
    hidden: bool,
}

#[derive(Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
struct Catalog {
    version: u8,
    revision: String,
    startup: String,
    last: String,
    items: Vec<Profile>,
}

#[derive(Default)]
pub(super) struct Profiles(Option<Scope>);

struct Scope {
    instance: Store,
    primary: String,
    current: String,
}

fn bad(message: &'static str) -> io::Error {
    io::Error::other(message)
}

fn unavailable() -> io::Error {
    bad("Profiles are available in a regular Epoch Next installation.")
}

fn damaged() -> io::Error {
    bad("Couldn’t read this profile list. Its contents have been left in place.")
}

fn stale() -> io::Error {
    bad("The list of profiles changed. Reopen Profiles and try again.")
}

fn primary_name(data: &Value) -> io::Result<&str> {
    data["primary"]
        .as_str()
        .filter(|v| matches!(*v, "default" | "developer"))
        .ok_or_else(unavailable)
}

fn generated(id: &str) -> bool {
    id.strip_prefix("p-")
        .is_some_and(|s| s.len() == 32 && s.bytes().all(|c| c.is_ascii_hexdigit() && !c.is_ascii_uppercase()))
}

fn clean(name: &str) -> io::Result<&str> {
    let name = name.trim();
    if name.is_empty()
        || name.encode_utf16().count() > 32
        || name.chars().any(|c| {
            c.is_control() || matches!(c, '\u{202a}'..='\u{202e}' | '\u{2066}'..='\u{2069}' | '\u{200b}' | '\u{feff}')
        })
    {
        return Err(bad("Use a name between 1 and 32 characters."));
    }
    Ok(name)
}

fn checked_id(value: &Value) -> io::Result<&str> {
    value["id"].as_str().ok_or_else(stale)
}

fn initials(name: &str) -> String {
    name.split_whitespace()
        .filter_map(|s| s.chars().next())
        .take(2)
        .flat_map(char::to_uppercase)
        .take(2)
        .collect::<String>()
}

impl Profile {
    fn summary(&self, current: &str) -> Value {
        json!({"id":self.id,"name":self.name,"color":self.color,"hidden":self.hidden,
            "current":self.id==current,"initials":initials(&self.name)})
    }
}

impl Catalog {
    fn initial(primary: &str) -> Self {
        Self {
            version: 1,
            revision: "0".into(),
            startup: primary.into(),
            last: primary.into(),
            items: vec![Profile {
                id: primary.into(),
                name: "Personal".into(),
                color: COLORS[0].into(),
                hidden: false,
            }],
        }
    }

    fn visible(&self, id: &str) -> bool {
        self.items.iter().any(|item| item.id == id && !item.hidden)
    }

    fn find(&self, id: &str) -> io::Result<&Profile> {
        self.items.iter().find(|r| r.id == id).ok_or_else(stale)
    }

    fn validate(&self, primary: &str) -> io::Result<()> {
        let mut names = HashSet::new();
        let mut ids = HashSet::new();
        if self.version != 1
            || self.items.len() > LIMIT
            || self.items.first().is_none_or(|r| r.id != primary || r.hidden)
            || !self.visible(&self.last)
            || (self.startup != LAST && !self.visible(&self.startup))
            || (self.revision != "0" && Uuid::parse_str(&self.revision).is_err())
            || self.items.iter().any(|r| {
                (r.id != primary && !generated(&r.id))
                    || !ids.insert(&r.id)
                    || !names.insert(r.name.to_lowercase())
                    || !COLORS.contains(&r.color.as_str())
                    || clean(&r.name).ok() != Some(&r.name)
            })
        {
            return Err(damaged());
        }
        Ok(())
    }

    fn read(instance: &Store, primary: &str) -> io::Result<Self> {
        let source = if instance
            .resolve(FILENAME)
            .and_then(|path| path.try_exists())
            .map_err(|_| damaged())?
        {
            FILENAME
        } else {
            LEGACY_FILENAME
        };
        let Some(bytes) = read_bytes(instance, source, MAX_SIZE).map_err(|_| damaged())? else {
            return Ok(Self::initial(primary));
        };
        let list: Self = serde_json::from_slice(&bytes).map_err(|_| damaged())?;
        list.validate(primary)?;
        Ok(list)
    }

    fn summary(&self, scope: &Scope) -> Value {
        let next = COLORS
            .iter()
            .find(|c| !self.items.iter().any(|r| r.color == **c))
            .copied()
            .unwrap_or(COLORS[self.items.len() % COLORS.len()]);
        json!({"ok":true,"revision":self.revision,"current":scope.current,"primary":scope.primary,
            "items":self.items.iter().map(|r|r.summary(&scope.current)).collect::<Vec<_>>(),
            "startup":self.startup,"colors":COLORS,"nextColor":next,"full":self.items.len()>=LIMIT})
    }

    fn target(&self, scope: &Scope, id: &str) -> io::Result<Value> {
        if !self.visible(id) {
            return Err(stale());
        }
        scope.checked_path(id)?;
        Ok(json!({"ok":true,"open":id,"current":scope.current == id}))
    }

    fn edit(&mut self, scope: &Scope, method: &str, data: &Value) -> io::Result<Option<String>> {
        match method {
            "create" | "save" => {
                let name = clean(data["name"].as_str().unwrap_or_default())?;
                let color = data["color"]
                    .as_str()
                    .filter(|c| COLORS.contains(c))
                    .ok_or_else(|| bad("Choose a profile color."))?;
                let id = if method == "save" {
                    Some(checked_id(data)?)
                } else {
                    None
                };
                if self
                    .items
                    .iter()
                    .any(|r| Some(r.id.as_str()) != id && r.name.to_lowercase() == name.to_lowercase())
                {
                    return Err(bad("There’s already a profile with this name."));
                }
                if let Some(id) = id {
                    let row = self.items.iter_mut().find(|r| r.id == id).ok_or_else(stale)?;
                    row.name = name.to_owned();
                    row.color = color.to_owned();
                } else {
                    if self.items.len() >= LIMIT {
                        return Err(bad("This installation already has 32 profiles."));
                    }
                    let id = format!("p-{}", Uuid::new_v4().simple());
                    scope.checked_path(&id)?;
                    self.items.push(Profile {
                        id: id.clone(),
                        name: name.into(),
                        color: color.into(),
                        hidden: false,
                    });
                    return Ok(Some(id));
                }
            }
            "hide" | "restore" => {
                let id = checked_id(data)?;
                let hiding = method == "hide";
                if id == scope.primary || (hiding && id == scope.current) {
                    return Err(bad("Keep this profile in the switcher."));
                }
                let row = self
                    .items
                    .iter_mut()
                    .find(|r| r.id == id && r.hidden != hiding)
                    .ok_or_else(stale)?;
                row.hidden = hiding;
                if hiding {
                    if self.startup == id {
                        self.startup.clone_from(&scope.primary);
                    }
                    if self.last == id {
                        self.last.clone_from(&scope.primary);
                    }
                }
            }
            "prefer" => {
                let id = checked_id(data)?;
                if id != LAST && !self.visible(id) {
                    return Err(stale());
                }
                self.startup = id.to_owned();
                if id == LAST && self.visible(&scope.current) {
                    self.last.clone_from(&scope.current);
                }
            }
            _ => return Err(unavailable()),
        }
        Ok(None)
    }
}

impl Scope {
    fn bind(store: &Store, data: &Value) -> io::Result<Self> {
        let primary = primary_name(data)?;
        let current = data["identifier"].as_str().ok_or_else(unavailable)?;
        let root = store.root();
        let parent = root
            .parent()
            .filter(|v| v.ends_with("Profiles"))
            .ok_or_else(unavailable)?;
        let base = parent
            .parent()
            .filter(|v| v.is_absolute() && v.ends_with("EpochNext"))
            .ok_or_else(unavailable)?;
        if root.file_name().and_then(|v| v.to_str()) != Some(current) || (current != primary && !generated(current)) {
            return Err(unavailable());
        }
        let scope = Self {
            instance: Store::new(base),
            primary: primary.into(),
            current: current.into(),
        };
        scope.checked_path(current)?;
        Ok(scope)
    }

    fn checked_path(&self, id: &str) -> io::Result<()> {
        if id != self.primary && !generated(id) {
            return Err(unavailable());
        }
        let path = self
            .instance
            .resolve(&format!("Profiles/{id}"))
            .map_err(|_| unavailable())?;
        match path.symlink_metadata() {
            Ok(meta) if meta.is_dir() => Ok(()),
            Err(error) if error.kind() == io::ErrorKind::NotFound => Ok(()),
            _ => Err(unavailable()),
        }
    }

    fn lock(&self) -> io::Result<File> {
        let busy = || bad("Profiles are being updated in another window. Try again.");
        let path = self.instance.resolve(".epoch-profiles.lock").map_err(|_| unavailable())?;
        let mut options = OpenOptions::new();
        options.read(true).write(true).create(true).truncate(false);
        #[cfg(unix)]
        {
            use std::os::unix::fs::OpenOptionsExt;
            options.mode(0o600).custom_flags(libc::O_NOFOLLOW | libc::O_NONBLOCK);
        }
        let file = options.open(path).map_err(|_| unavailable())?;
        if !file.metadata().is_ok_and(|m| m.is_file()) {
            return Err(unavailable());
        }
        file.try_lock().map_err(|_| busy())?;
        Ok(file)
    }

    fn call(&self, method: &str, data: &Value) -> io::Result<Value> {
        let load = || {
            let list = Catalog::read(&self.instance, &self.primary)?;
            list.find(&self.current).map_err(|_| unavailable())?;
            Ok::<_, io::Error>(list)
        };
        match method {
            "list" | "bind" => return Ok(load()?.summary(self)),
            "initials" => return Ok(json!(initials(data["name"].as_str().unwrap_or_default()))),
            "manage" => {
                let input = data["input"].as_str().unwrap_or_default();
                let query = crate::bar::profile_input(input).ok_or_else(unavailable)?;
                let list = load()?;
                let mut summary = list.summary(self);
                if let Some((action, name)) = query.split_once(char::is_whitespace)
                    && action.eq_ignore_ascii_case("new")
                {
                    summary["draft"] = json!(clean(name)?);
                } else if query.eq_ignore_ascii_case("new") {
                    summary["draft"] = json!("");
                } else if !query.is_empty() {
                    let needle = clean(query)?.to_lowercase();
                    if let Some(row) = list.items.iter().find(|r| !r.hidden && r.name.to_lowercase() == needle) {
                        return list.target(self, &row.id);
                    }
                    summary["query"] = json!(query);
                }
                return Ok(summary);
            }
            "open" => {
                let list = load()?;
                if data["revision"] != list.revision {
                    return Err(stale());
                }
                return list.target(self, checked_id(data)?);
            }
            "activated" => {
                let list = load()?;
                if list.startup != LAST || list.last == self.current || !list.visible(&self.current) {
                    return Ok(list.summary(self));
                }
            }
            "create" | "save" | "hide" | "restore" | "prefer" => (),
            _ => return Err(unavailable()),
        }
        // Other profile processes have their own STATE mutex. Lock only the
        // small registry transaction, never while inviting or starting a UI.
        let _lock = self.lock()?;
        let mut list = load()?;
        let mut created = None;
        if method == "activated" {
            if list.startup != LAST || list.last == self.current || !list.visible(&self.current) {
                return Ok(list.summary(self));
            }
            list.last.clone_from(&self.current);
        } else {
            if data["revision"] != list.revision {
                return Err(stale());
            }
            created = list.edit(self, method, data)?;
            list.revision = Uuid::new_v4().simple().to_string();
        }
        list.validate(&self.primary)?;
        let bytes = serde_json::to_vec(&list).map_err(|_| damaged())?;
        if bytes.len() > MAX_SIZE {
            return Err(damaged());
        }
        self.instance
            .write_bytes_no_backup(FILENAME, &bytes)
            .map_err(|_| bad("Couldn’t save profiles. Check available disk space and try again."))?;
        let mut result = list.summary(self);
        if let Some(id) = created {
            result["created"] = json!(id);
        }
        Ok(result)
    }
}

fn startup(data: &Value) -> io::Result<Value> {
    let path = Path::new(data["root"].as_str().ok_or_else(unavailable)?);
    let primary = primary_name(data)?;
    if !path.is_absolute() || !path.ends_with("EpochNext") {
        return Err(unavailable());
    }
    let scope = Scope {
        instance: Store::new(path),
        primary: primary.into(),
        current: primary.into(),
    };
    let list = Catalog::read(&scope.instance, primary)?;
    let id = if list.startup == LAST {
        &list.last
    } else {
        &list.startup
    };
    if id == primary {
        return Ok(Value::Null);
    }
    scope.checked_path(id)?;
    Ok(json!(id))
}

// A named identity has four independent platform roots. Test them before
// Ladybird creates directories or opens a store in any one of them.
fn paths(data: &Value) -> io::Result<Value> {
    let id = checked_id(data)?;
    if !generated(id) {
        return Ok(json!(true));
    }
    let roots = data["roots"]
        .as_array()
        .filter(|v| v.len() == 4)
        .ok_or_else(unavailable)?;
    for base in roots {
        let path = Path::new(base.as_str().ok_or_else(unavailable)?);
        if !path.is_absolute() || !path.ends_with("EpochNext") {
            return Err(unavailable());
        }
        let scope = Scope {
            instance: Store::new(path),
            primary: primary_name(data)?.into(),
            current: id.into(),
        };
        scope.checked_path(id)?;
    }
    Ok(json!(true))
}

impl Profiles {
    pub(super) fn answer(&mut self, store: Option<&Store>, method: &str, data: &str) -> Value {
        let mut run = || {
            let p: Value = (data.len() <= 16 * 1024)
                .then(|| serde_json::from_str(data).ok())
                .flatten()
                .ok_or_else(unavailable)?;
            if method == "startup" {
                return startup(&p);
            }
            if method == "paths" {
                return paths(&p);
            }
            if method == "focus" {
                let store = store.ok_or_else(unavailable)?;
                let current = store
                    .root()
                    .file_name()
                    .and_then(|v| v.to_str())
                    .ok_or_else(unavailable)?;
                let scope = Scope::bind(store, &json!({"primary":primary_name(&p)?,"identifier":current}))?;
                let list = Catalog::read(&scope.instance, &scope.primary)?;
                return Ok(json!(list.items.len() > 1 && list.visible(current)));
            }
            if method == "bind" {
                self.0 = None;
                self.0 = Some(Scope::bind(store.ok_or_else(unavailable)?, &p)?);
            }
            self.0.as_ref().ok_or_else(unavailable)?.call(method, &p)
        };
        run().unwrap_or_else(|e| json!({"ok":false,"message":e.to_string()}))
    }
}
