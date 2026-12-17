/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Epoch Browser's saved logins, read live and read-only.
//!
//! Epoch Browser owns `vault.bin`. Epoch Next never writes, renames or copies it.
//! The derived key and the decrypted logins live in this session only and are
//! dropped when the feature is turned off, the linked profile changes or a
//! Epoch Next profile is initialised. Pages see counts and profile names, never
//! a username, password or key: those leave only through the native FFI.

use crate::import::{self, Source};
use crate::platform::Platform;
use crate::settings;
use serde_json::{Value, json};
use std::io::Read;
use std::time::SystemTime;
use zeroize::{Zeroize, Zeroizing};

pub(crate) const UNREADABLE: &str = "Epoch Browser’s logins could not be read";
const NEWER: &str = "Epoch Browser’s logins use a newer format";
const LOCKED: &str = "This profile is locked in Epoch Browser";
const OFF: &str = "Turn on Epoch Browser logins in Epoch Next settings";
const KEYCHAIN: &str = "macOS did not unlock Epoch Browser’s logins";
const MAX_VAULT: u64 = 64 * 1024 * 1024;
const MAX_LOGINS: usize = 10_000;

pub(crate) struct Login {
    pub id: String,
    origin: url::Origin,
    pub username: Zeroizing<String>,
    pub password: Zeroizing<String>,
    at: f64,
}

#[derive(Default)]
pub(crate) struct Session {
    key: Option<Zeroizing<[u8; 16]>>,
    stamp: Option<(u64, SystemTime)>,
    logins: Vec<Login>,
    error: Option<&'static str>,
}

pub(crate) fn storage_service(root: &crate::storage::Store) -> &'static str {
    if root.root().ends_with("epoch-browser") {
        "epoch-browser Safe Storage"
    } else {
        "Epoch Browser Safe Storage"
    }
}

impl Session {
    fn fail(&mut self, error: &'static str) -> &'static str {
        *self = Self { error: Some(error), ..Default::default() };
        error
    }
}

/// In fixture mode (`EPOCH_IMPORT_FROM`), the real Keychain is never consulted.
fn fixture() -> bool {
    std::env::var_os("EPOCH_IMPORT_FROM").is_some()
}

fn derive(secret: &[u8]) -> Zeroizing<[u8; 16]> {
    use hmac::{Hmac, Mac};
    // PBKDF2-HMAC-SHA1, salt "saltysalt", 1003 rounds, one 20-byte block.
    let mac = <Hmac<sha1::Sha1> as Mac>::new_from_slice(secret).expect("HMAC takes any key length");
    let round = |input: &[u8]| {
        let mut m = mac.clone();
        m.update(input);
        Zeroizing::new(<[u8; 20]>::from(m.finalize().into_bytes()))
    };
    let mut u = round(b"saltysalt\0\0\0\x01");
    let mut t = u.clone();
    for _ in 1..1003 {
        u = round(&*u);
        t.iter_mut().zip(u.iter()).for_each(|(a, b)| *a ^= b);
    }
    let mut key = Zeroizing::new([0u8; 16]);
    key.copy_from_slice(&t[..16]);
    key
}

fn decrypt(key: &[u8; 16], bytes: &[u8]) -> Option<Zeroizing<Vec<u8>>> {
    use cbc::cipher::{BlockDecryptMut, KeyIvInit, block_padding::Pkcs7};
    let body = bytes.strip_prefix(b"v10")?;
    if body.is_empty() || body.len() % 16 != 0 {
        return None;
    }
    let mut buffer = Zeroizing::new(body.to_vec());
    let length = cbc::Decryptor::<aes::Aes128>::new(key.into(), &[b' '; 16].into())
        .decrypt_padded_mut::<Pkcs7>(&mut buffer)
        .ok()?
        .len();
    buffer.truncate(length);
    Some(buffer)
}

fn wipe(value: &mut Value) {
    match value {
        Value::String(text) => text.zeroize(),
        Value::Array(rows) => rows.iter_mut().for_each(wipe),
        Value::Object(map) => map.values_mut().for_each(wipe),
        _ => {}
    }
}

fn web_origin(address: &str) -> Option<url::Origin> {
    let url = url::Url::parse(address).ok()?;
    (matches!(url.scheme(), "http" | "https") && url.host().is_some() && url.username().is_empty() && url.password().is_none())
        .then(|| url.origin())
}

fn login(row: &mut Value) -> Option<Login> {
    let row = row.as_object_mut()?;
    let id = row.get("id")?.as_str().filter(|id| id.len() == 16 && id.bytes().all(|c| matches!(c, b'0'..=b'9' | b'a'..=b'f')))?.to_owned();
    row.get("site")?.as_str()?;
    let origin = web_origin(row.get("origin")?.as_str()?)?;
    let at = row.get("at")?.as_f64().filter(|at| at.is_finite())?;
    let mut take = |key: &str| match row.get_mut(key)? {
        Value::String(text) => Some(Zeroizing::new(std::mem::take(text))),
        _ => None,
    };
    let username = take("username").filter(|name| name.chars().count() <= 256)?;
    let password = take("password").filter(|word| !word.is_empty() && word.chars().count() <= 1024)?;
    Some(Login { id, origin, username, password, at })
}

fn parse(plain: &[u8]) -> Result<Vec<Login>, &'static str> {
    let mut document: Value = serde_json::from_slice(plain).map_err(|_| UNREADABLE)?;
    let result = match document["v"].as_u64() {
        Some(1) => match document.get_mut("logins").and_then(Value::as_array_mut) {
            Some(rows) => {
                let mut logins = rows.iter_mut().filter_map(login).take(MAX_LOGINS).collect::<Vec<_>>();
                logins.sort_by(|a, b| b.at.total_cmp(&a.at));
                Ok(logins)
            }
            None => Err(UNREADABLE),
        },
        Some(v) if v > 1 => Err(NEWER),
        _ => Err(UNREADABLE),
    };
    // TOTP seeds, grants and skipped rows must not linger in freed memory.
    wipe(&mut document);
    result
}

/// Opens the linked profile's vault read-only, re-checking Electron's lock markers each time.
fn open_vault(temporary: bool, profile: &str) -> Result<(std::fs::File, (u64, SystemTime)), &'static str> {
    let source = Source::discover(import::source_root(temporary).map_err(|_| UNREADABLE)?).map_err(|_| UNREADABLE)?;
    let meta = source.profiles.get(profile).ok_or(UNREADABLE)?;
    if meta["locked"] == true {
        return Err(LOCKED);
    }
    let relative = if profile == "legacy" { "vault.bin".to_owned() } else { format!("Profiles/{profile}/vault.bin") };
    let file = import::open(&source.root, &relative, MAX_VAULT).ok().flatten().ok_or(UNREADABLE)?;
    let metadata = file.metadata().map_err(|_| UNREADABLE)?;
    Ok((file, (metadata.len(), metadata.modified().map_err(|_| UNREADABLE)?)))
}

fn read_vault(file: std::fs::File, key: &[u8; 16]) -> Result<Vec<Login>, &'static str> {
    let mut bytes = Vec::new();
    file.take(MAX_VAULT).read_to_end(&mut bytes).map_err(|_| UNREADABLE)?;
    parse(&decrypt(key, &bytes).ok_or(UNREADABLE)?)
}

fn linked(store: &settings::Store) -> Result<String, &'static str> {
    match store.electron_logins() {
        (true, Some(profile)) => Ok(profile),
        _ => Err(OFF),
    }
}

impl Session {
    /// Re-reads the vault when its size or modification time changed. Any failure forgets the key.
    fn refresh(&mut self, store: &settings::Store, temporary: bool) -> Result<(), &'static str> {
        let profile = linked(store).map_err(|error| self.fail(error))?;
        let Some(key) = self.key.clone() else { return Err(self.error.unwrap_or(UNREADABLE)) };
        let (file, stamp) = open_vault(temporary, &profile).map_err(|error| self.fail(error))?;
        if self.stamp != Some(stamp) {
            self.logins = read_vault(file, &key).map_err(|error| self.fail(error))?;
            self.stamp = Some(stamp);
        }
        Ok(())
    }

    #[cfg(test)]
    pub(crate) fn status(&self, store: &settings::Store, temporary: bool) -> Value {
        self.status_for(Platform::current(), store, temporary)
    }

    pub(crate) fn status_for(&self, platform: Platform, store: &settings::Store, temporary: bool) -> Value {
        if !platform.electron_link() {
            return json!({
                "available": false, "found": false, "profiles": [],
                "default": Value::Null, "on": false, "profile": Value::Null,
                "unlocked": false, "count": Value::Null, "error": Value::Null, "service": Value::Null,
            });
        }
        let (on, profile) = store.electron_logins();
        let source = import::source_root(temporary).and_then(Source::discover);
        let profiles = source.as_ref().map(|s| s.profiles.values().map(|p| json!({"id":p["id"],"name":p["name"],"locked":p["locked"] == true})).collect::<Vec<_>>());
        let service = source.as_ref().ok().filter(|_| on && !fixture()).map(|s| storage_service(&s.root));
        json!({
            "available": true,
            "found": source.is_ok(), "profiles": profiles.unwrap_or_default(),
            "default": source.as_ref().map(|s| s.default.clone()).ok(),
            "on": on, "profile": profile, "unlocked": self.key.is_some(),
            "count": self.key.as_ref().map(|_| self.logins.len()), "error": self.error, "service": service,
        })
    }

    /// The consent step. Turning on, off or to another profile always forgets the key and cache.
    #[cfg(test)]
    pub(crate) fn set(&mut self, store: &mut settings::Store, on: bool, profile: Option<&str>, temporary: bool) -> Result<(), &'static str> {
        self.set_for(Platform::current(), store, on, profile, temporary)
    }

    pub(crate) fn set_for(&mut self, platform: Platform, store: &mut settings::Store, on: bool, profile: Option<&str>, temporary: bool) -> Result<(), &'static str> {
        *self = Self::default();
        if !platform.electron_link() {
            return Err("Epoch Browser link is unavailable on this platform");
        }
        let profile = match (on, profile) {
            (false, _) => store.electron_logins().1,
            (true, chosen) => {
                let source = Source::discover(import::source_root(temporary).map_err(|_| UNREADABLE)?).map_err(|_| UNREADABLE)?;
                let id = chosen.unwrap_or(&source.default);
                let meta = source.profiles.get(id).ok_or(UNREADABLE)?;
                if meta["locked"] == true {
                    return Err(self.fail(LOCKED));
                }
                Some(id.to_owned())
            }
        };
        store.set_electron_logins(on, profile.as_deref()).map_err(|_| "Could not save this setting")
    }

    /// Derives the key and keeps it only when the linked vault decrypts and parses.
    #[cfg(test)]
    pub(crate) fn unlock(&mut self, store: &settings::Store, secret: Option<&[u8]>, temporary: bool) -> Result<usize, &'static str> {
        self.unlock_for(Platform::current(), store, secret, temporary)
    }

    pub(crate) fn unlock_for(&mut self, platform: Platform, store: &settings::Store, secret: Option<&[u8]>, temporary: bool) -> Result<usize, &'static str> {
        *self = Self::default();
        if !platform.electron_link() {
            return Err(UNREADABLE);
        }
        let profile = linked(store).map_err(|error| self.fail(error))?;
        let secret = if fixture() {
            std::env::var_os("EPOCH_LINK_SECRET").map(|value| Zeroizing::new(value.into_encoded_bytes()))
        } else {
            secret.map(|bytes| Zeroizing::new(bytes.to_vec()))
        };
        // Outside fixture mode no secret means macOS refused or the owner cancelled its prompt.
        let refused = if fixture() { UNREADABLE } else { KEYCHAIN };
        let secret = secret.filter(|bytes| !bytes.is_empty() && bytes.len() <= 4096).ok_or_else(|| self.fail(refused))?;
        let key = derive(&secret);
        let (file, stamp) = open_vault(temporary, &profile).map_err(|error| self.fail(error))?;
        let logins = read_vault(file, &key).map_err(|error| self.fail(error))?;
        *self = Self { key: Some(key), stamp: Some(stamp), logins, error: None };
        Ok(self.logins.len())
    }

    fn matching(&self, page: &url::Origin) -> impl Iterator<Item = &Login> {
        self.logins.iter().filter(move |login| login.origin == *page)
    }

    /// Ids and usernames saved for exactly this page's origin, newest first.
    #[cfg(test)]
    pub(crate) fn logins(&mut self, store: &settings::Store, page: &str, temporary: bool) -> Result<Value, &'static str> {
        self.logins_for(Platform::current(), store, page, temporary)
    }

    pub(crate) fn logins_for(&mut self, platform: Platform, store: &settings::Store, page: &str, temporary: bool) -> Result<Value, &'static str> {
        if !platform.electron_link() {
            return Err(UNREADABLE);
        }
        let origin = web_origin(page).ok_or(UNREADABLE)?;
        self.refresh(store, temporary)?;
        let rows = self.matching(&origin).map(|login| json!({"id":login.id,"username":login.username.as_str()})).collect::<Vec<_>>();
        Ok(json!({"host": url::Url::parse(page).ok().and_then(|u| u.host_str().map(str::to_owned)), "logins": rows}))
    }

    /// The only way a password leaves the core: the chosen login, for exactly its own origin.
    #[cfg(test)]
    pub(crate) fn fill(&mut self, store: &settings::Store, id: &str, page: &str, temporary: bool) -> Result<(Zeroizing<String>, Zeroizing<String>), &'static str> {
        self.fill_for(Platform::current(), store, id, page, temporary)
    }

    pub(crate) fn fill_for(&mut self, platform: Platform, store: &settings::Store, id: &str, page: &str, temporary: bool) -> Result<(Zeroizing<String>, Zeroizing<String>), &'static str> {
        if !platform.electron_link() {
            return Err(UNREADABLE);
        }
        let origin = web_origin(page).ok_or(UNREADABLE)?;
        self.refresh(store, temporary)?;
        let login = self.matching(&origin).find(|login| login.id == id).ok_or(UNREADABLE)?;
        Ok((login.username.clone(), login.password.clone()))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use base64::Engine;
    use std::fs;
    use std::path::PathBuf;
    use std::sync::Mutex;

    // Tests share the process environment (EPOCH_IMPORT_FROM / EPOCH_LINK_SECRET).
    pub(crate) static ENVIRONMENT: Mutex<()> = Mutex::new(());

    const VAULT: &str = "djEw+4X9OLXC9Ij8VTC/DBYEAqlV4N6k8lU9qkjaUiVgfo9Tm2vC6AoxIO2QrzRmiKUR73zKWeoT5xnA+VcNa3S9JPYiGBRGlxEUwctfcm6+sgBsmQHVANDdMWCqBIZB2qkJLj4u1MPEYygo2/lvyaygDmSC3vd83/58h0AJFkll6vbd4ZHT86sg6pyc9TYkXif6cJPYvblroy4SrDFPi3Oicq96Vzw1gJReYCRMzl+snk3F+uGLP0THJzZrJ1TotEnh+Yd+umTD0tm6F6Y61EJGeL2Mib8SZrOj/Ce1A+2haIKARzMjIAnbrMu+3QTAX6ZztG9MMgqv0wdoMq783LL07oRZOL02GtLrp5GJLEGeUjXQxxOV2A6hLvZil5fyX0jykMBq2fnkn1Ep0zajVNMkPsLK1SNTIuj7VgmHaDq91dv5WU/iJCaOoeTYNBQ/rfUb5yRjzFyn544Uib4eHx4YALXOHBND53X6KMPGWZ7QAA93CaBm1L/TKoMpZVMAKCDEZhkVVgqJjA+U4mzaLzub6MsxBY6L+R7oJQzVIiNbWiO8+4ieOLtpL1x225IZy2b2WFtoyKcU1jnc5pm9cFyiJ4B4pEKerlBBE5BFPbUPNr3ZqTts61iFNUvr8Thq1gAM";
    const SECRET: &str = "fixture-safe-storage-secret";

    fn encrypt(key: &[u8; 16], plain: &[u8]) -> Vec<u8> {
        use cbc::cipher::{BlockEncryptMut, KeyIvInit, block_padding::Pkcs7};
        let mut buffer = vec![0u8; plain.len() + 16];
        let sealed = cbc::Encryptor::<aes::Aes128>::new(key.into(), &[b' '; 16].into())
            .encrypt_padded_b2b_mut::<Pkcs7>(plain, &mut buffer)
            .unwrap()
            .to_vec();
        [b"v10".as_slice(), &sealed].concat()
    }

    struct Fixture {
        root: PathBuf,
        store: settings::Store,
        _guard: std::sync::MutexGuard<'static, ()>,
    }

    impl Fixture {
        fn new(name: &str) -> Self {
            let guard = ENVIRONMENT.lock().unwrap_or_else(|e| e.into_inner());
            let root = std::env::temp_dir().join(format!("epoch-companion-{name}-{}", std::process::id()));
            let _ = fs::remove_dir_all(&root);
            fs::create_dir_all(root.join("electron/Profiles/abcd1234")).unwrap();
            fs::create_dir_all(root.join("next")).unwrap();
            fs::write(root.join("electron/profiles.json"), r#"{"v":1,"last":"abcd1234"}"#).unwrap();
            fs::write(root.join("electron/Profiles/abcd1234/profile.json"), r#"{"name":"Work"}"#).unwrap();
            let vault = base64::engine::general_purpose::STANDARD.decode(VAULT).unwrap();
            fs::write(root.join("electron/Profiles/abcd1234/vault.bin"), vault).unwrap();
            // SAFETY: serialised by ENVIRONMENT.
            unsafe {
                std::env::set_var("EPOCH_IMPORT_FROM", root.join("electron"));
                std::env::set_var("EPOCH_LINK_SECRET", SECRET);
            }
            let store = settings::Store::open(&root.join("next"));
            Self { root, store, _guard: guard }
        }

        fn vault(&self) -> PathBuf {
            self.root.join("electron/Profiles/abcd1234/vault.bin")
        }

        fn rewrite(&self, plain: &str) {
            fs::write(self.vault(), encrypt(&derive(SECRET.as_bytes()), plain.as_bytes())).unwrap();
            // A same-size rewrite within one second must still look different.
            let later = SystemTime::now() + std::time::Duration::from_secs(5);
            fs::File::options().write(true).open(self.vault()).unwrap().set_modified(later).unwrap();
        }

        fn unlocked(&mut self) -> Session {
            let mut session = Session::default();
            session.set(&mut self.store, true, None, true).unwrap();
            assert_eq!(session.unlock(&self.store, None, true), Ok(3));
            session
        }
    }

    impl Drop for Fixture {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.root);
            unsafe {
                std::env::remove_var("EPOCH_IMPORT_FROM");
                std::env::remove_var("EPOCH_LINK_SECRET");
            }
        }
    }

    fn usernames(value: &Value) -> Vec<&str> {
        value["logins"].as_array().unwrap().iter().map(|row| row["username"].as_str().unwrap()).collect()
    }

    #[test]
    fn known_answer_vector_decrypts_electron_safe_storage() {
        let key = derive(SECRET.as_bytes());
        let hex = key.iter().map(|b| format!("{b:02x}")).collect::<String>();
        assert_eq!(hex, "e21a21994fc6f629b01548cc1435f66c");
        let bytes = base64::engine::general_purpose::STANDARD.decode(VAULT).unwrap();
        let logins = parse(&decrypt(&key, &bytes).unwrap()).unwrap();
        assert_eq!(logins.len(), 3);
        let ann = logins.iter().find(|l| l.id == "00112233445566aa").unwrap();
        assert_eq!((ann.username.as_str(), ann.password.as_str(), ann.at), ("ann@example.test", "correct horse", 1_700_000_000_000.0));
        let bob = logins.iter().find(|l| l.id == "00112233445566bb").unwrap();
        assert_eq!((bob.username.as_str(), bob.password.as_str(), bob.at), ("bob", "b0b-secret", 1_700_000_001_000.0));
        let local = logins.iter().find(|l| l.id == "00112233445566cc").unwrap();
        assert_eq!((local.origin.ascii_serialization().as_str(), local.username.as_str(), local.password.as_str()), ("http://localhost:3000", "", "local-only"));
    }

    #[test]
    fn wrong_key_and_missing_secret_leave_no_state() {
        let mut fixture = Fixture::new("wrong");
        let mut session = Session::default();
        session.set(&mut fixture.store, true, None, true).unwrap();
        unsafe { std::env::set_var("EPOCH_LINK_SECRET", "not-the-secret") };
        assert_eq!(session.unlock(&fixture.store, None, true), Err(UNREADABLE));
        assert!(session.key.is_none() && session.logins.is_empty() && session.stamp.is_none());
        assert_eq!(session.status(&fixture.store, true)["unlocked"], false);
        // In fixture mode a secret handed in by the caller is never used.
        unsafe { std::env::remove_var("EPOCH_LINK_SECRET") };
        assert_eq!(session.unlock(&fixture.store, Some(SECRET.as_bytes()), true), Err(UNREADABLE));
        assert!(session.key.is_none());
        assert!(session.logins(&fixture.store, "https://example.test/", true).is_err());
        assert!(session.fill(&fixture.store, "00112233445566aa", "https://example.test/", true).is_err());
    }

    #[test]
    fn newer_format_and_malformed_rows() {
        let mut fixture = Fixture::new("format");
        fixture.rewrite(r#"{"v":2,"logins":[]}"#);
        let mut session = Session::default();
        session.set(&mut fixture.store, true, None, true).unwrap();
        assert_eq!(session.unlock(&fixture.store, None, true), Err(NEWER));
        assert!(session.key.is_none());
        let good = |id: &str, at: u64| format!(r#"{{"id":"{id}","site":"a.test","origin":"https://a.test","username":"u{at}","password":"p","at":{at}}}"#);
        fixture.rewrite(&format!(
            r#"{{"v":1,"logins":[{},{},7,{{"id":"00112233445566dd"}},
            {{"id":"00112233445566EE","site":"a.test","origin":"https://a.test","username":"x","password":"p","at":1}},
            {{"id":"00112233445566ff","site":"a.test","origin":"ftp://a.test","username":"x","password":"p","at":1}},
            {{"id":"0011223344556600","site":"a.test","origin":"https://a.test","username":"x","password":"","at":1}},
            {{"id":"0011223344556611","site":"a.test","origin":"https://a.test","username":"x","password":"{}","at":1}},
            {{"id":"0011223344556622","site":"a.test","origin":"https://a.test","username":"{}","password":"p","at":1}},
            {{"id":"0011223344556633","site":5,"origin":"https://a.test","username":"x","password":"p","at":1}}],"grants":{{"x":"y"}}}}"#,
            good("0011223344556644", 1), good("0011223344556655", 9), "p".repeat(1025), "u".repeat(257)
        ));
        assert_eq!(session.unlock(&fixture.store, None, true), Ok(2));
        assert_eq!(usernames(&session.logins(&fixture.store, "https://a.test/x", true).unwrap()), ["u9", "u1"]);
        let many = (0..10_005).map(|n| good(&format!("{n:016x}"), n)).collect::<Vec<_>>().join(",");
        fixture.rewrite(&format!(r#"{{"v":1,"logins":[{many}]}}"#));
        assert_eq!(session.unlock(&fixture.store, None, true), Ok(10_000));
    }

    #[test]
    fn exact_origin_matching() {
        let mut fixture = Fixture::new("origin");
        let mut session = fixture.unlocked();
        let mut names = |page: &str| session.logins(&fixture.store, page, true).map(|v| usernames(&v).iter().map(|s| s.to_string()).collect::<Vec<_>>());
        assert_eq!(names("https://example.test").unwrap(), ["bob", "ann@example.test"]);
        assert_eq!(names("https://example.test:443/sign-in/?next=/#top").unwrap(), ["bob", "ann@example.test"]);
        assert!(names("http://example.test/").unwrap().is_empty());
        assert!(names("https://example.test:8443/").unwrap().is_empty());
        assert!(names("https://www.example.test/").unwrap().is_empty());
        assert!(names("https://test/").unwrap().is_empty());
        assert_eq!(names("http://localhost:3000/login").unwrap(), [""]);
        assert!(names("http://localhost/").unwrap().is_empty());
        assert!(names("https://localhost:3000/").unwrap().is_empty());
        assert!(names("https://user:pw@example.test/").is_err());
        assert!(names("about:blank").is_err());
        let (user, password) = session.fill(&fixture.store, "00112233445566aa", "https://example.test/login", true).unwrap();
        assert_eq!((user.as_str(), password.as_str()), ("ann@example.test", "correct horse"));
        assert!(session.fill(&fixture.store, "00112233445566aa", "http://example.test/login", true).is_err());
        assert!(session.fill(&fixture.store, "00112233445566cc", "https://example.test/login", true).is_err());
        assert!(session.fill(&fixture.store, "00112233445566aa", "https://sub.example.test/", true).is_err());
    }

    #[test]
    fn refreshes_after_change_and_refuses_new_lock() {
        let mut fixture = Fixture::new("refresh");
        let mut session = fixture.unlocked();
        fixture.rewrite(r#"{"v":1,"logins":[{"id":"00112233445566ab","site":"example.test","origin":"https://example.test","username":"new","password":"pw","at":5}]}"#);
        assert_eq!(usernames(&session.logins(&fixture.store, "https://example.test/", true).unwrap()), ["new"]);
        // A lock that appears after unlock: either marker refuses and forgets the key.
        fs::write(fixture.root.join("electron/Profiles/abcd1234/profile.json"), r#"{"name":"Work","locked":true}"#).unwrap();
        assert_eq!(session.logins(&fixture.store, "https://example.test/", true), Err(LOCKED));
        assert!(session.key.is_none() && session.logins.is_empty());
        fs::write(fixture.root.join("electron/Profiles/abcd1234/profile.json"), r#"{"name":"Work"}"#).unwrap();
        let mut session = fixture.unlocked_after_rewrite();
        fs::write(fixture.root.join("electron/profiles.json"), r#"{"v":1,"locks":["abcd1234"]}"#).unwrap();
        assert_eq!(session.fill(&fixture.store, "00112233445566ab", "https://example.test/", true).err(), Some(LOCKED));
        // A locked profile can't be turned on or unlocked.
        assert_eq!(session.set(&mut fixture.store, true, Some("abcd1234"), true), Err(LOCKED));
        assert_eq!(session.unlock(&fixture.store, None, true), Err(LOCKED));
        assert!(session.key.is_none());
    }

    impl Fixture {
        fn unlocked_after_rewrite(&mut self) -> Session {
            let mut session = Session::default();
            session.set(&mut self.store, true, None, true).unwrap();
            assert_eq!(session.unlock(&self.store, None, true), Ok(1));
            session
        }
    }

    #[test]
    fn oversize_and_symlinked_vaults_are_refused() {
        let mut fixture = Fixture::new("size");
        let mut session = Session::default();
        session.set(&mut fixture.store, true, None, true).unwrap();
        let file = fs::File::options().write(true).open(fixture.vault()).unwrap();
        file.set_len(MAX_VAULT + 1).unwrap();
        assert_eq!(session.unlock(&fixture.store, None, true), Err(UNREADABLE));
        let elsewhere = fixture.root.join("elsewhere.bin");
        fs::write(&elsewhere, base64::engine::general_purpose::STANDARD.decode(VAULT).unwrap()).unwrap();
        fs::remove_file(fixture.vault()).unwrap();
        std::os::unix::fs::symlink(&elsewhere, fixture.vault()).unwrap();
        assert_eq!(session.unlock(&fixture.store, None, true), Err(UNREADABLE));
        assert!(session.key.is_none());
        // Read-only: the source vault was never touched.
        assert!(fs::symlink_metadata(fixture.vault()).unwrap().file_type().is_symlink());
    }

    #[test]
    fn turning_off_or_switching_profile_drops_state_and_persists_only_the_choice() {
        let mut fixture = Fixture::new("off");
        let mut session = fixture.unlocked();
        let status = session.status(&fixture.store, true);
        assert_eq!((status["on"].clone(), status["profile"].clone(), status["count"].clone()), (json!(true), json!("abcd1234"), json!(3)));
        assert_eq!(status["service"], Value::Null);
        session.set(&mut fixture.store, false, None, true).unwrap();
        assert!(session.key.is_none() && session.logins.is_empty());
        assert_eq!(session.logins(&fixture.store, "https://example.test/", true), Err(OFF));
        let saved = fs::read_to_string(fixture.root.join("next").join(settings::FILE_NAME)).unwrap();
        assert!(saved.contains("abcd1234") && !saved.contains("correct horse") && !saved.contains("ann@"));
        let mut session = fixture.unlocked();
        assert_eq!(session.set(&mut fixture.store, true, Some("nope1234"), true), Err(UNREADABLE));
        assert!(session.key.is_none());
        // Without the fixture override a temporary profile has no source at all.
        unsafe { std::env::remove_var("EPOCH_IMPORT_FROM") };
        assert_eq!(session.status(&fixture.store, true)["found"], false);
        assert!(session.set(&mut fixture.store, true, None, true).is_err());
    }
}
