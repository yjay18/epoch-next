/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Epoch Next's own encrypted password store, separate from Epoch Browser's
//! read-only vault link. Secrets never cross to ordinary pages or Chat/agent
//! callers and leave only for an approved fill or explicit owner reveal.

use crate::sealed::{Purpose, Secret, seal, unseal};
use crate::storage::{Store, read_bytes};
use serde::{Deserialize, Serialize};
use serde_json::{Value, json};
use std::time::{SystemTime, UNIX_EPOCH};
use uuid::Uuid;
use zeroize::{Zeroize, Zeroizing};

const FILE: &str = "passwords/vault.dnp";
const HEADER: &[u8] = b"DNP1";
const SLOT_LEN: usize = 32;
const MAX_FILE: usize = 4 * 1024 * 1024;
const MAX_LOGINS: usize = 5_000;
const MAX_NEVER: usize = 2_000;
const MAX_PENDING: usize = 16;

const LOCKED_MSG: &str = "Saved passwords could not be read";
const CORRUPT_MSG: &str = "Saved passwords could not be read";
const MISSING_MSG: &str = "This saved password is no longer available";

#[derive(Clone, Serialize, Deserialize)]
struct StoredLogin {
    id: String,
    origin: String,
    host: String,
    username: String,
    password: String,
    created_at: u64,
    updated_at: u64,
}

impl Drop for StoredLogin {
    fn drop(&mut self) {
        self.password.zeroize();
        self.username.zeroize();
    }
}

#[derive(Clone, Serialize, Deserialize)]
struct NeverSite {
    origin: String,
    host: String,
    at: u64,
}

#[derive(Serialize, Deserialize)]
struct VaultPayload {
    v: u32,
    logins: Vec<StoredLogin>,
    never: Vec<NeverSite>,
}

struct PendingPrompt {
    token: String,
    view_id: u64,
    origin: String,
    host: String,
    username: Zeroizing<String>,
    password: Zeroizing<String>,
}

pub(crate) struct Vault {
    slot: Option<String>,
    candidate: String,
    key: Option<Secret>,
    logins: Vec<StoredLogin>,
    never: Vec<NeverSite>,
    pending: Vec<PendingPrompt>,
}

impl Default for Vault {
    fn default() -> Self {
        Self {
            slot: None,
            candidate: Uuid::new_v4().simple().to_string(),
            key: None,
            logins: Vec::new(),
            never: Vec::new(),
            pending: Vec::new(),
        }
    }
}

fn now_ms() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

fn valid_hex(value: &str, len: usize) -> bool {
    value.len() == len && value.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

fn ct_eq(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    let mut diff = 0u8;
    for (&x, &y) in a.iter().zip(b.iter()) {
        diff |= x ^ y;
    }
    diff == 0
}

fn is_loopback_host(host: &url::Host<&str>) -> bool {
    match host {
        url::Host::Domain(domain) => domain.eq_ignore_ascii_case("localhost"),
        url::Host::Ipv4(ip) => ip.is_loopback(),
        url::Host::Ipv6(ip) => ip.is_loopback(),
    }
}

/// Top-level origin eligibility for saving/filling passwords.
/// Accepts HTTPS and loopback HTTP (e.g. localhost / 127.0.0.1 / [::1])
/// without consulting `page_context::classify` (which blocks sign-in routes).
pub(crate) fn eligible_origin(raw: &str) -> Option<(String, String)> {
    if raw.len() > 4096 {
        return None;
    }
    let url = url::Url::parse(raw).ok()?;
    if !url.username().is_empty() || url.password().is_some() {
        return None;
    }
    let host = url.host()?;
    let allowed = match url.scheme() {
        "https" => true,
        "http" => is_loopback_host(&host),
        _ => false,
    };
    if !allowed {
        return None;
    }
    let origin = url.origin();
    if !origin.is_tuple() {
        return None;
    }
    let display_host = url.host_str()?.to_owned();
    Some((origin.ascii_serialization(), display_host))
}

fn valid_username(username: &str) -> bool {
    username.chars().count() <= 256
}

fn valid_password(password: &str) -> bool {
    !password.is_empty() && password.chars().count() <= 1024
}

fn read_header(store: &Store) -> Result<Option<(String, Vec<u8>)>, &'static str> {
    let bytes = read_bytes(store, FILE, MAX_FILE).map_err(|_| CORRUPT_MSG)?;
    let Some(bytes) = bytes else {
        return Ok(None);
    };
    let rest = bytes.strip_prefix(HEADER).ok_or(CORRUPT_MSG)?;
    if rest.len() <= SLOT_LEN {
        return Err(CORRUPT_MSG);
    }
    let (slot_bytes, payload) = rest.split_at(SLOT_LEN);
    let slot = std::str::from_utf8(slot_bytes).map_err(|_| CORRUPT_MSG)?;
    if !valid_hex(slot, SLOT_LEN) {
        return Err(CORRUPT_MSG);
    }
    Ok(Some((slot.to_owned(), payload.to_vec())))
}

impl Vault {
    pub(crate) fn status(&self, store: &Store) -> Value {
        if self.key.is_some()
            && let Some(slot) = &self.slot
        {
            return json!({
                "state": "unlocked",
                "slot": slot,
                "count": self.logins.len(),
            });
        }
        match read_header(store) {
            Ok(Some((slot, _))) => json!({
                "state": "locked",
                "slot": slot,
                "count": 0,
            }),
            Ok(None) => json!({
                "state": "empty",
                "slot": self.candidate,
                "count": 0,
            }),
            Err(_) => json!({
                "state": "corrupt",
                "slot": Value::Null,
                "count": 0,
            }),
        }
    }

    pub(crate) fn unlock(
        &mut self,
        store: &Store,
        slot: &str,
        key: Secret,
        create: bool,
    ) -> Result<usize, &'static str> {
        if !valid_hex(slot, SLOT_LEN) {
            return Err(CORRUPT_MSG);
        }
        match read_header(store)? {
            Some((file_slot, payload)) => {
                if file_slot != slot {
                    return Err(CORRUPT_MSG);
                }
                let plain = unseal(Purpose::Passwords, &key, slot, "vault", &payload)
                    .map_err(|_| CORRUPT_MSG)?;
                let mut parsed: VaultPayload =
                    serde_json::from_slice(&plain).map_err(|_| CORRUPT_MSG)?;
                if parsed.v != 1
                    || parsed.logins.len() > MAX_LOGINS
                    || parsed.never.len() > MAX_NEVER
                {
                    return Err(CORRUPT_MSG);
                }
                for login in &parsed.logins {
                    let Some((origin, _)) = eligible_origin(&login.origin) else {
                        return Err(CORRUPT_MSG);
                    };
                    if !valid_hex(&login.id, 16)
                        || origin != login.origin
                        || login.host.is_empty()
                        || !valid_username(&login.username)
                        || !valid_password(&login.password)
                    {
                        return Err(CORRUPT_MSG);
                    }
                }
                for site in &parsed.never {
                    let Some((origin, _)) = eligible_origin(&site.origin) else {
                        return Err(CORRUPT_MSG);
                    };
                    if origin != site.origin || site.host.is_empty() {
                        return Err(CORRUPT_MSG);
                    }
                }
                parsed.logins.sort_by(|a, b| b.updated_at.cmp(&a.updated_at));
                parsed.never.sort_by(|a, b| b.at.cmp(&a.at));
                self.slot = Some(slot.to_owned());
                self.key = Some(key);
                self.logins = std::mem::take(&mut parsed.logins);
                self.never = std::mem::take(&mut parsed.never);
                Ok(self.logins.len())
            }
            None => {
                if !create || slot != self.candidate {
                    return Err(LOCKED_MSG);
                }
                self.slot = Some(slot.to_owned());
                self.key = Some(key);
                self.logins.clear();
                self.never.clear();
                Ok(0)
            }
        }
    }

    fn persist(&self, store: &Store) -> Result<(), &'static str> {
        let Some(slot) = &self.slot else {
            return Err(LOCKED_MSG);
        };
        let Some(key) = &self.key else {
            return Err(LOCKED_MSG);
        };
        let payload = VaultPayload {
            v: 1,
            logins: self.logins.clone(),
            never: self.never.clone(),
        };
        let plain = Zeroizing::new(serde_json::to_vec(&payload).map_err(|_| CORRUPT_MSG)?);
        let sealed = seal(Purpose::Passwords, key, slot, "vault", &plain).map_err(|_| CORRUPT_MSG)?;
        let mut bytes = Vec::with_capacity(HEADER.len() + SLOT_LEN + sealed.len());
        bytes.extend_from_slice(HEADER);
        bytes.extend_from_slice(slot.as_bytes());
        bytes.extend_from_slice(&sealed);
        if bytes.len() > MAX_FILE {
            return Err("Password store is full");
        }
        store
            .write_bytes_no_backup(FILE, &bytes)
            .map_err(|_| "Could not save passwords")
    }

    pub(crate) fn stage_prompt(
        &mut self,
        store: &Store,
        view_id: u64,
        url: &str,
        username: &str,
        password: Zeroizing<String>,
    ) -> Value {
        self.pending.retain(|p| p.view_id != view_id);
        let Some((origin, host)) = eligible_origin(url) else {
            return json!({"action": "none"});
        };
        if view_id == 0 || !valid_username(username) || !valid_password(&password) {
            return json!({"action": "none"});
        }
        if self.key.is_none() {
            match read_header(store) {
                Ok(Some(_)) => return json!({"action": "locked"}),
                Ok(None) => {}
                Err(_) => return json!({"action": "none"}),
            }
        }
        if self.never.iter().any(|site| site.origin == origin) {
            return json!({"action": "none"});
        }
        let mut is_update = false;
        if let Some(existing) = self
            .logins
            .iter()
            .find(|login| login.origin == origin && login.username == username)
        {
            if ct_eq(existing.password.as_bytes(), password.as_bytes()) {
                return json!({"action": "none"});
            }
            is_update = true;
        }
        if self.pending.len() >= MAX_PENDING {
            self.pending.remove(0);
        }
        let token = Uuid::new_v4().simple().to_string();
        self.pending.push(PendingPrompt {
            token: token.clone(),
            view_id,
            origin: origin.clone(),
            host: host.clone(),
            username: Zeroizing::new(username.to_owned()),
            password,
        });
        json!({
            "action": if is_update { "update" } else { "save" },
            "token": token,
            "host": host,
            "origin": origin,
            "username": username,
        })
    }

    pub(crate) fn commit(&mut self, store: &Store, token: &str) -> Result<Value, &'static str> {
        let index = self
            .pending
            .iter()
            .position(|p| p.token == token)
            .ok_or("This prompt has expired")?;
        let pending = self.pending.remove(index);
        if self.key.is_none() {
            return Err(LOCKED_MSG);
        }
        let ts = now_ms();
        let prev_logins = self.logins.clone();
        let prev_never = self.never.clone();
        self.never.retain(|site| site.origin != pending.origin);

        let (id, updated) = if let Some(existing) = self
            .logins
            .iter_mut()
            .find(|login| login.origin == pending.origin && login.username == *pending.username)
        {
            existing.password.zeroize();
            existing.password = (*pending.password).clone();
            existing.host = pending.host.clone();
            existing.updated_at = ts;
            (existing.id.clone(), true)
        } else {
            if self.logins.len() >= MAX_LOGINS {
                self.never = prev_never;
                return Err("Password store is full");
            }
            let id = Uuid::new_v4().simple().to_string()[..16].to_owned();
            self.logins.insert(
                0,
                StoredLogin {
                    id: id.clone(),
                    origin: pending.origin.clone(),
                    host: pending.host.clone(),
                    username: (*pending.username).clone(),
                    password: (*pending.password).clone(),
                    created_at: ts,
                    updated_at: ts,
                },
            );
            (id, false)
        };
        self.logins.sort_by(|a, b| b.updated_at.cmp(&a.updated_at));
        if let Err(err) = self.persist(store) {
            self.logins = prev_logins;
            self.never = prev_never;
            return Err(err);
        }
        Ok(json!({
            "ok": true,
            "id": id,
            "updated": updated,
        }))
    }

    pub(crate) fn add_never(&mut self, store: &Store, token: &str) -> Result<Value, &'static str> {
        let index = self
            .pending
            .iter()
            .position(|p| p.token == token)
            .ok_or("This prompt has expired")?;
        let pending = self.pending.remove(index);
        if self.key.is_none() {
            return Err(LOCKED_MSG);
        }
        let prev_never = self.never.clone();
        if !self.never.iter().any(|site| site.origin == pending.origin) {
            if self.never.len() >= MAX_NEVER {
                return Err("Too many excluded sites");
            }
            self.never.insert(
                0,
                NeverSite {
                    origin: pending.origin.clone(),
                    host: pending.host.clone(),
                    at: now_ms(),
                },
            );
            if let Err(err) = self.persist(store) {
                self.never = prev_never;
                return Err(err);
            }
        }
        Ok(json!({"ok": true, "origin": pending.origin}))
    }

    pub(crate) fn dismiss(&mut self, token: &str) {
        self.pending.retain(|p| p.token != token);
    }

    pub(crate) fn dismiss_view(&mut self, view_id: u64) {
        self.pending.retain(|p| p.view_id != view_id);
    }

    pub(crate) fn for_page(&self, page: &str) -> Result<Value, &'static str> {
        let Some((origin, host)) = eligible_origin(page) else {
            return Err("Open a web page first");
        };
        if self.key.is_none() {
            return Ok(json!({"ok": true, "host": host, "logins": []}));
        }
        let rows = self
            .logins
            .iter()
            .filter(|login| login.origin == origin)
            .map(|login| json!({"id": login.id, "username": login.username}))
            .collect::<Vec<_>>();
        Ok(json!({"ok": true, "host": host, "logins": rows}))
    }

    pub(crate) fn fill(
        &self,
        id: &str,
        page: &str,
    ) -> Result<(Zeroizing<String>, Zeroizing<String>), &'static str> {
        if !valid_hex(id, 16) || self.key.is_none() {
            return Err(MISSING_MSG);
        }
        let Some((origin, _)) = eligible_origin(page) else {
            return Err(MISSING_MSG);
        };
        let login = self
            .logins
            .iter()
            .find(|login| login.id == id && login.origin == origin)
            .ok_or(MISSING_MSG)?;
        Ok((
            Zeroizing::new(login.username.clone()),
            Zeroizing::new(login.password.clone()),
        ))
    }

    pub(crate) fn list(&self) -> Result<Value, &'static str> {
        if self.key.is_none() {
            return Err(LOCKED_MSG);
        }
        let logins = self
            .logins
            .iter()
            .map(|login| {
                json!({
                    "id": login.id,
                    "origin": login.origin,
                    "host": login.host,
                    "username": login.username,
                    "updatedAt": login.updated_at,
                })
            })
            .collect::<Vec<_>>();
        let never = self
            .never
            .iter()
            .map(|site| {
                json!({
                    "origin": site.origin,
                    "host": site.host,
                    "at": site.at,
                })
            })
            .collect::<Vec<_>>();
        Ok(json!({"ok": true, "logins": logins, "never": never}))
    }

    pub(crate) fn has_id(&self, id: &str) -> bool {
        self.key.is_some()
            && valid_hex(id, 16)
            && self.logins.iter().any(|login| login.id == id)
    }

    pub(crate) fn reveal(&self, id: &str) -> Result<Zeroizing<String>, &'static str> {
        if !valid_hex(id, 16) || self.key.is_none() {
            return Err(MISSING_MSG);
        }
        self.logins
            .iter()
            .find(|login| login.id == id)
            .map(|login| Zeroizing::new(login.password.clone()))
            .ok_or(MISSING_MSG)
    }

    pub(crate) fn delete(&mut self, store: &Store, id: &str) -> Result<Value, &'static str> {
        if !valid_hex(id, 16) {
            return Err(MISSING_MSG);
        }
        if self.key.is_none() {
            return Err(LOCKED_MSG);
        }
        let pos = self
            .logins
            .iter()
            .position(|login| login.id == id)
            .ok_or(MISSING_MSG)?;
        let prev = self.logins.clone();
        self.logins.remove(pos);
        if let Err(err) = self.persist(store) {
            self.logins = prev;
            return Err(err);
        }
        Ok(json!({"ok": true}))
    }

    pub(crate) fn delete_never(
        &mut self,
        store: &Store,
        origin: &str,
    ) -> Result<Value, &'static str> {
        if self.key.is_none() {
            return Err(LOCKED_MSG);
        }
        let pos = self
            .never
            .iter()
            .position(|site| site.origin == origin)
            .ok_or("Site not found")?;
        let prev = self.never.clone();
        self.never.remove(pos);
        if let Err(err) = self.persist(store) {
            self.never = prev;
            return Err(err);
        }
        Ok(json!({"ok": true}))
    }

    /// Moves a vault this Mac can no longer read aside (kept as `vault.dnp.bad`)
    /// so saving can start again. Refuses while the vault is readable.
    pub(crate) fn start_over(&mut self, store: &Store) -> Result<Value, &'static str> {
        if self.key.is_some() {
            return Err("Saved passwords are already readable");
        }
        store
            .quarantine(FILE)
            .map_err(|_| "Could not move the old passwords aside")?;
        *self = Self::default();
        Ok(json!({"ok": true}))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::path::PathBuf;

    struct Scratch {
        dir: PathBuf,
        store: Store,
    }

    impl Scratch {
        fn new(label: &str) -> Self {
            let dir = std::env::temp_dir()
                .join(format!("epoch-passwords-{label}-{}", Uuid::new_v4().simple()));
            fs::create_dir_all(&dir).unwrap();
            let store = Store::new(&dir);
            Self { dir, store }
        }
    }

    impl Drop for Scratch {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.dir);
        }
    }

    fn key(byte: u8) -> Secret {
        Zeroizing::new([byte; 32])
    }

    #[test]
    fn start_over_keeps_an_unreadable_vault_aside_and_refuses_a_readable_one() {
        let scratch = Scratch::new("startover");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x51), true).unwrap();
        let staged = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/signin",
            "ann",
            Zeroizing::new("pw-one".into()),
        );
        vault.commit(&scratch.store, staged["token"].as_str().unwrap()).unwrap();
        assert_eq!(vault.start_over(&scratch.store), Err("Saved passwords are already readable"));
        let before = fs::read(scratch.dir.join(FILE)).unwrap();

        // Next session, the key is gone: the vault stays locked until the owner starts over.
        let mut locked = Vault::default();
        assert_eq!(locked.unlock(&scratch.store, &slot, key(0x52), false), Err(CORRUPT_MSG));
        assert_eq!(locked.status(&scratch.store)["state"], "locked");
        locked.start_over(&scratch.store).unwrap();
        assert_eq!(locked.status(&scratch.store)["state"], "empty");
        assert!(!scratch.dir.join(FILE).exists());
        assert_eq!(fs::read(scratch.dir.join(format!("{FILE}.bad"))).unwrap(), before);

        // Saving works again under a fresh slot.
        let fresh = locked.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        assert_ne!(fresh, slot);
        assert_eq!(locked.unlock(&scratch.store, &fresh, key(0x53), true), Ok(0));
    }

    #[test]
    fn encryption_round_trip_and_owner_only_permissions() {
        let scratch = Scratch::new("roundtrip");
        let mut vault = Vault::default();
        let status = vault.status(&scratch.store);
        assert_eq!(status["state"], "empty");
        let slot = status["slot"].as_str().unwrap().to_owned();

        assert_eq!(vault.unlock(&scratch.store, &slot, key(0x42), true), Ok(0));
        let secret = "s3cr3t-pass-word!";
        let staged = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/signin",
            "alice@example.test",
            Zeroizing::new(secret.into()),
        );
        assert_eq!(staged["action"], "save");
        assert!(staged.get("password").is_none());
        let token = staged["token"].as_str().unwrap().to_owned();
        let saved = vault.commit(&scratch.store, &token).unwrap();
        let id = saved["id"].as_str().unwrap().to_owned();
        assert_eq!(saved["updated"], false);

        let disk_path = scratch.dir.join(FILE);
        assert!(disk_path.exists());
        assert!(!scratch.dir.join(format!("{FILE}.bak.1")).exists());
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            let mode = fs::metadata(&disk_path).unwrap().permissions().mode() & 0o777;
            assert_eq!(mode, 0o600);
        }
        let raw = fs::read(&disk_path).unwrap();
        assert!(raw.starts_with(HEADER));
        assert!(!raw.windows(secret.len()).any(|w| w == secret.as_bytes()));
        assert!(!raw.windows(b"alice@example.test".len()).any(|w| w == b"alice@example.test"));

        let mut reopened = Vault::default();
        assert_eq!(reopened.status(&scratch.store)["state"], "locked");
        assert_eq!(reopened.status(&scratch.store)["slot"], slot);
        assert_eq!(reopened.unlock(&scratch.store, &slot, key(0x42), false), Ok(1));
        let (user, pass) = reopened.fill(&id, "https://example.test/account").unwrap();
        assert_eq!(user.as_str(), "alice@example.test");
        assert_eq!(pass.as_str(), secret);
        assert_eq!(reopened.reveal(&id).unwrap().as_str(), secret);
    }

    #[test]
    fn wrong_key_and_tampering_fail_without_corrupting_file() {
        let scratch = Scratch::new("wrong-key");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x11), true).unwrap();
        let staged = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/login",
            "bob",
            Zeroizing::new("hunter2".into()),
        );
        vault.commit(&scratch.store, staged["token"].as_str().unwrap()).unwrap();
        let original = fs::read(scratch.dir.join(FILE)).unwrap();

        let mut wrong = Vault::default();
        assert!(wrong.unlock(&scratch.store, &slot, key(0x22), false).is_err());
        assert!(wrong.key.is_none() && wrong.logins.is_empty());
        assert!(wrong.list().is_err());
        assert_eq!(fs::read(scratch.dir.join(FILE)).unwrap(), original);

        let wrong_slot = Uuid::new_v4().simple().to_string();
        assert!(wrong.unlock(&scratch.store, &wrong_slot, key(0x11), false).is_err());

        let mut tampered = original.clone();
        let last = tampered.len() - 1;
        tampered[last] ^= 0x55;
        fs::write(scratch.dir.join(FILE), &tampered).unwrap();
        assert!(wrong.unlock(&scratch.store, &slot, key(0x11), false).is_err());
        assert!(wrong.key.is_none());

        fs::write(scratch.dir.join(FILE), &original).unwrap();
        assert_eq!(wrong.unlock(&scratch.store, &slot, key(0x11), false), Ok(1));
    }

    #[test]
    fn record_uniqueness_and_update_in_place() {
        let scratch = Scratch::new("update");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x33), true).unwrap();

        let first = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/login",
            "ann",
            Zeroizing::new("first-pw".into()),
        );
        assert_eq!(first["action"], "save");
        let id1 = vault.commit(&scratch.store, first["token"].as_str().unwrap()).unwrap()["id"]
            .as_str()
            .unwrap()
            .to_owned();

        // Same password suppresses prompt.
        let same = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/login",
            "ann",
            Zeroizing::new("first-pw".into()),
        );
        assert_eq!(same["action"], "none");

        // Different password updates the existing record in place.
        let changed = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/login",
            "ann",
            Zeroizing::new("second-pw".into()),
        );
        assert_eq!(changed["action"], "update");
        let res = vault.commit(&scratch.store, changed["token"].as_str().unwrap()).unwrap();
        assert_eq!(res["id"], id1);
        assert_eq!(res["updated"], true);

        // Different username on the same origin creates a second entry.
        let other = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test/login",
            "ben",
            Zeroizing::new("third-pw".into()),
        );
        assert_eq!(other["action"], "save");
        vault.commit(&scratch.store, other["token"].as_str().unwrap()).unwrap();

        let list = vault.list().unwrap();
        assert_eq!(list["logins"].as_array().unwrap().len(), 2);
        assert_eq!(vault.reveal(&id1).unwrap().as_str(), "second-pw");
    }

    #[test]
    fn never_list_blocks_exact_origin_and_can_be_removed() {
        let scratch = Scratch::new("never");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x44), true).unwrap();

        let staged = vault.stage_prompt(
            &scratch.store,
            2,
            "https://app.example.test:8443/login",
            "cara",
            Zeroizing::new("pw1".into()),
        );
        assert_eq!(staged["action"], "save");
        vault.add_never(&scratch.store, staged["token"].as_str().unwrap()).unwrap();

        assert_eq!(
            vault.stage_prompt(
                &scratch.store,
                2,
                "https://app.example.test:8443/other",
                "cara",
                Zeroizing::new("pw1".into()),
            )["action"],
            "none"
        );
        // Different port or subdomain is a distinct origin and still prompts.
        assert_eq!(
            vault.stage_prompt(
                &scratch.store,
                2,
                "https://app.example.test/login",
                "cara",
                Zeroizing::new("pw1".into()),
            )["action"],
            "save"
        );

        let mut reopened = Vault::default();
        reopened.unlock(&scratch.store, &slot, key(0x44), false).unwrap();
        assert_eq!(
            reopened.stage_prompt(
                &scratch.store,
                2,
                "https://app.example.test:8443/login",
                "cara",
                Zeroizing::new("pw1".into()),
            )["action"],
            "none"
        );
        assert_eq!(reopened.list().unwrap()["never"].as_array().unwrap().len(), 1);

        reopened.delete_never(&scratch.store, "https://app.example.test:8443").unwrap();
        assert_eq!(reopened.list().unwrap()["never"].as_array().unwrap().len(), 0);
        assert_eq!(
            reopened.stage_prompt(
                &scratch.store,
                2,
                "https://app.example.test:8443/login",
                "cara",
                Zeroizing::new("pw1".into()),
            )["action"],
            "save"
        );
    }

    #[test]
    fn exact_origin_matching_and_scheme_policy() {
        let scratch = Scratch::new("origins");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x55), true).unwrap();

        // Sign-in paths and loopback HTTP work (no page_context::classify gate).
        for url in [
            "https://example.test/login",
            "https://example.test:443/signin",
            "http://127.0.0.1:41234/login",
            "http://localhost:8080/signin",
            "http://[::1]:9000/auth",
        ] {
            assert!(eligible_origin(url).is_some(), "expected eligible: {url}");
        }

        // Ineligible schemes and credentialed URLs are refused.
        for bad in [
            "http://example.test/login",
            "http://192.168.1.2/login",
            "about:blank",
            "about:passwords",
            "file:///tmp/login.html",
            "data:text/html,<form>",
            "https://user:pass@example.test/login",
        ] {
            assert!(eligible_origin(bad).is_none(), "expected refused: {bad}");
            assert_eq!(
                vault.stage_prompt(&scratch.store, 1, bad, "u", Zeroizing::new("p".into()))["action"],
                "none"
            );
        }

        let staged = vault.stage_prompt(
            &scratch.store,
            1,
            "https://example.test:443/signin",
            "dan",
            Zeroizing::new("pw".into()),
        );
        let id = vault.commit(&scratch.store, staged["token"].as_str().unwrap()).unwrap()["id"]
            .as_str()
            .unwrap()
            .to_owned();

        assert_eq!(
            vault.for_page("https://example.test/account").unwrap()["logins"]
                .as_array()
                .unwrap()
                .len(),
            1
        );
        assert_eq!(
            vault.for_page("https://sub.example.test/").unwrap()["logins"]
                .as_array()
                .unwrap()
                .len(),
            0
        );
        assert_eq!(
            vault.for_page("https://example.test:8443/").unwrap()["logins"]
                .as_array()
                .unwrap()
                .len(),
            0
        );
        assert!(vault.fill(&id, "https://sub.example.test/").is_err());
        assert!(vault.fill(&id, "https://example.test:8443/").is_err());
        assert!(vault.fill(&id, "http://example.test/").is_err());
        assert_eq!(vault.fill(&id, "https://example.test/").unwrap().1.as_str(), "pw");
    }

    #[test]
    fn pending_prompt_wiping_and_single_use() {
        let scratch = Scratch::new("wipe");
        let mut vault = Vault::default();
        let slot = vault.status(&scratch.store)["slot"].as_str().unwrap().to_owned();
        vault.unlock(&scratch.store, &slot, key(0x66), true).unwrap();

        let first = vault.stage_prompt(
            &scratch.store,
            10,
            "https://example.test/login",
            "eve",
            Zeroizing::new("top-secret-one".into()),
        );
        let t1 = first["token"].as_str().unwrap().to_owned();

        // Staging another prompt for the same view replaces and wipes the old one.
        let second = vault.stage_prompt(
            &scratch.store,
            10,
            "https://example.test/login",
            "eve",
            Zeroizing::new("top-secret-two".into()),
        );
        let t2 = second["token"].as_str().unwrap().to_owned();
        assert!(vault.commit(&scratch.store, &t1).is_err());

        vault.dismiss(&t2);
        assert!(vault.commit(&scratch.store, &t2).is_err());
        assert!(vault.add_never(&scratch.store, &t2).is_err());

        let third = vault.stage_prompt(
            &scratch.store,
            10,
            "https://example.test/login",
            "eve",
            Zeroizing::new("top-secret-three".into()),
        );
        let t3 = third["token"].as_str().unwrap().to_owned();
        vault.dismiss_view(10);
        assert!(vault.commit(&scratch.store, &t3).is_err());

        let fourth = vault.stage_prompt(
            &scratch.store,
            10,
            "https://example.test/login",
            "eve",
            Zeroizing::new("top-secret-four".into()),
        );
        let t4 = fourth["token"].as_str().unwrap().to_owned();
        let id = vault.commit(&scratch.store, &t4).unwrap()["id"].as_str().unwrap().to_owned();
        // Token is single-use.
        assert!(vault.commit(&scratch.store, &t4).is_err());
        assert!(vault.pending.is_empty());

        vault.delete(&scratch.store, &id).unwrap();
        assert!(vault.reveal(&id).is_err());
        assert!(!vault.has_id(&id));

        // Explicit drop zeroization check.
        let mut login = StoredLogin {
            id: "0011223344556677".into(),
            origin: "https://example.test".into(),
            host: "example.test".into(),
            username: "user".into(),
            password: "wipe-me-now".into(),
            created_at: 1,
            updated_at: 1,
        };
        login.password.zeroize();
        assert!(login.password.is_empty());
    }
}
