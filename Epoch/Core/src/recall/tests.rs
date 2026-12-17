/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;
use std::time::{Duration, Instant};
use zeroize::Zeroizing;

const NOW: u64 = 500 * 86_400_000;
const SLOT: &str = "8b002198d4c04c92a590af9f3c4234ba";
const SOURCE: &str = "https://guide.test/shore";
struct Temporary(Store);
impl Temporary {
    fn new() -> Self {
        let path = std::env::temp_dir().join(format!("epoch-recall-{}", Uuid::new_v4()));
        fs::create_dir(&path).unwrap();
        Self(Store::new(path))
    }
}
impl Drop for Temporary {
    fn drop(&mut self) {
        fs::remove_dir_all(self.0.root()).unwrap();
    }
}

fn secret() -> Secret {
    Zeroizing::new([42; 32])
}
fn capture(url: &str, text: &str) -> Value {
    let source = json!({"url":url,"sensitive":false,"blocks":[[2,"text",text.repeat(12)]]});
    json!({"op":"capture","url":url,"title":"Notebook of the coast","capture":source.to_string()})
}
fn create(store: &Store) -> Archive {
    Archive::open(store, SLOT.into(), secret(), true, NOW).unwrap()
}
fn page_path(store: &Store, id: &str) -> std::path::PathBuf {
    store.resolve(&format!("recall/pages/{id}.dnr")).unwrap()
}

#[test]
fn archive_is_sealed_reopens_and_authenticates_the_slot_record_name_and_ciphertext() {
    let tmp = Temporary::new();
    let store = &tmp.0;
    let mut archive = create(store);
    assert!(
        archive
            .capture(store, &capture(SOURCE, "Seagrass secret "), NOW)
            .unwrap()
    );
    assert!(
        archive
            .capture(store, &capture("https://guide.test/salt", "Salt spray "), NOW)
            .unwrap()
    );
    let first = page_path(store, &archive.records[0].0.doc.id);
    let second = page_path(store, &archive.records[1].0.doc.id);
    let sealed = fs::read(&first).unwrap();
    let original = fs::read(&second).unwrap();
    assert!(!String::from_utf8_lossy(&sealed).contains("Seagrass"));
    assert!(!String::from_utf8_lossy(&sealed).contains("guide.test"));
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(fs::metadata(&first).unwrap().permissions().mode() & 0o777, 0o600);
    }
    drop(archive);
    assert!(Archive::open(store, SLOT.into(), Zeroizing::new([41; 32]), false, NOW).is_err());
    assert!(Archive::open(store, SLOT.into(), secret(), true, NOW).is_err());
    assert_eq!(fs::read(&first).unwrap(), sealed);
    let good = Archive::open(store, SLOT.into(), secret(), false, NOW).unwrap();
    assert_eq!(good.records.len(), 2);
    fs::write(&second, &sealed).unwrap();
    let mut corrupted = sealed.clone();
    corrupted[25] ^= 1;
    fs::write(&first, &corrupted).unwrap();
    let data = Archive::open(store, SLOT.into(), secret(), false, NOW).unwrap();
    assert_eq!(data.status()["unavailable"], 2);
    assert_eq!(data.records.len(), 0);
    assert_eq!(data.bytes, sealed.len() * 2);
    assert_ne!(original, sealed);
    assert_eq!(fs::read(&first).unwrap(), corrupted);
}

#[test]
fn settings_exclude_subdomains_apply_retention_and_pause_without_deleting_other_pages() {
    let tmp = Temporary::new();
    let store = &tmp.0;
    let mut a = create(store);
    for (url, age) in [
        ("https://notes.guide.test/a", 1),
        ("https://another.test/", 35),
        ("https://else.test/", 2),
    ] {
        assert!(
            a.capture(store, &capture(url, "Sunlight at low tide "), NOW - age * 86_400_000)
                .unwrap()
        );
    }
    let paused =
        Preferences::from(&json!({"days":30,"paused":true,"excluded":["www.guide.test","guide.test"]})).unwrap();
    assert_eq!(paused.excluded, vec!["guide.test"]);
    a.preferences(store, paused, NOW).unwrap();
    assert_eq!(a.records.len(), 1);
    assert!(
        !a.capture(store, &capture("https://another.test/", "Low tide in a bay "), NOW)
            .unwrap()
    );
    drop(a);
    let mut b = Archive::open(store, SLOT.into(), secret(), false, NOW).unwrap();
    assert_eq!(b.records.len(), 1);
    assert!(b.prefs.paused);
    let settings = fs::read(store.resolve("recall/store.dnr").unwrap()).unwrap();
    assert!(!String::from_utf8_lossy(&settings).contains("guide.test"));
    b.prefs.paused = false;
    assert!(
        !b.capture(store, &capture("https://x.guide.test/more", "Another low tide "), NOW)
            .unwrap()
    );
    let id = b.records[0].0.doc.id.clone();
    b.forget(store, &id).unwrap();
    assert_eq!(b.bytes, 0);
    assert!(!page_path(store, &id).exists());
    assert!(Preferences::from(&json!({"excluded":["*.test"],"days":30,"paused":false})).is_err());
}

#[test]
fn identity_collapses_headings_keeps_spa_routes_and_revokes_sensitive_pages() {
    let tmp = Temporary::new();
    let store = &tmp.0;
    let mut a = create(store);
    for url in [
        "https://guide.test/shore#a",
        "https://guide.test/shore#b",
        "https://guide.test/shore#/kelp",
    ] {
        assert!(
            a.capture(store, &capture(url, "A long article about the shore "), NOW)
                .unwrap()
        );
    }
    assert_eq!(a.records.len(), 2);
    for url in [
        "https://example.test/?access_token=secret",
        "https://payments.test/pay",
        "https://bank.test/",
        "https://user:pass@shore.test/",
        "file:///tmp/guide",
    ] {
        assert!(
            !a.capture(store, &capture(url, "Text from a sensitive page "), NOW)
                .unwrap()
        );
    }
    let mut request = capture(SOURCE, "A long article about the shore ");
    request["capture"] = json!(json!({"url":"https://other.test/","sensitive":true,"blocks":[]}).to_string());
    assert!(!a.capture(store, &request, NOW).unwrap());
    assert_eq!(a.records.len(), 2);
    request["capture"] = json!(json!({"url":SOURCE,"sensitive":true,"blocks":[]}).to_string());
    assert!(!a.capture(store, &request, NOW).unwrap());
    assert_eq!(a.records.len(), 1);
    assert_eq!(a.records[0].0.doc.url, "https://guide.test/shore#/kelp");
    assert_eq!(fs::read_dir(store.resolve("recall/pages").unwrap()).unwrap().count(), 1);
}

#[test]
fn local_library_omits_trash_disabled_chat_private_addresses_and_symlinks() {
    let tmp = Temporary::new();
    let store = &tmp.0;
    for (id, removed) in [("0123456789abcdef", Value::Null), ("0123456789abcdea", json!(4))] {
        store
            .write_json(
                &format!("docs/{id}.json"),
                &json!({"id":id,"title":"Ferns","markdown":"Seagrass","deletedAt":removed}),
            )
            .unwrap();
    }
    store
        .write_json(
            &format!("chat/threads/{SLOT}.json"),
            &json!({"id":SLOT,"title":"Past discussion","turns":[{"question":"Seagrass","answer":"Meadows"}]}),
        )
        .unwrap();
    #[cfg(unix)]
    {
        use std::os::unix::fs::symlink;
        let old = store.resolve("docs/0123456789abcdef.json").unwrap();
        symlink(old, store.resolve("docs/aaaaaaaaaaaaaaaa.json").unwrap()).unwrap();
    }
    let mut engine = Engine::new(store.clone());
    let request = json!({"op":"open","owner":1,"tabs":[{"title":"Seagrass","id":1,"url":SOURCE}],
        "history":[{"title":"Seagrass","url":"https://bank.test/private"}]});
    let status = engine.call(request.clone()).unwrap();
    assert_eq!(status["state"], "off");
    let query = json!({"op":"query","owner":1,"text":"seagrass","chat":true});
    assert_eq!(
        engine.call(query.clone()).unwrap()["items"].as_array().unwrap().len(),
        2
    );
    assert!(!store.resolve("recall").unwrap().exists());
    let mut open = request;
    open["chat"] = json!(true);
    engine.call(open).unwrap();
    assert_eq!(
        engine.call(query.clone()).unwrap()["items"].as_array().unwrap().len(),
        3
    );
    let mut restricted = query.clone();
    restricted["chat"] = json!(false);
    assert_eq!(engine.call(restricted).unwrap()["items"].as_array().unwrap().len(), 2);
    engine.call(json!({"op":"close","owner":1})).unwrap();
    assert!(engine.call(query).is_err());
    assert!(engine.library.records.is_empty());
}

fn wait(worker: &mut Service, store: &Store, ticket: u64) -> Value {
    assert_ne!(ticket, 0);
    let start = Instant::now();
    loop {
        let result = worker.handle(store, "poll", &ticket.to_string());
        let reply: Value = serde_json::from_str(&result).unwrap();
        if reply["pending"] != true {
            return reply;
        }
        assert!(start.elapsed() < Duration::from_secs(8));
        std::thread::yield_now();
    }
}
fn work(worker: &mut Service, store: &Store, p: Value) -> Value {
    let response: Value = serde_json::from_str(&worker.handle(store, "submit", &p.to_string())).unwrap();
    wait(worker, store, response["ticket"].as_u64().unwrap())
}

#[test]
fn damaged_settings_allow_search_without_replacing_the_key_or_files() {
    let tmp = Temporary::new();
    tmp.0.write_bytes_no_backup("recall/store.dnr", b"interrupted").unwrap();
    let mut engine = Engine::new(tmp.0.clone());
    let status = engine
        .call(json!({"op":"open","owner":1,"tabs":[{"title":"Marsh","url":SOURCE,"id":1}]}))
        .unwrap();
    assert_eq!(status["state"], "unavailable");
    assert!(status["slot"].is_null());
    let rows = engine.call(json!({"op":"query","owner":1,"text":"marsh"})).unwrap();
    assert_eq!(rows["items"][0]["kind"], "tab");
    assert_eq!(
        fs::read(tmp.0.resolve("recall/store.dnr").unwrap()).unwrap(),
        b"interrupted"
    );
}

#[test]
fn serial_worker_enforces_owner_pause_late_capture_lock_and_clear() {
    let tmp = Temporary::new();
    let store = &tmp.0;
    let mut service = Service::default();
    let raw = capture(SOURCE, "Living coast and dark green kelp ").to_string();
    assert_eq!(service.handle(store, "allowed", &raw), "0");
    let status = work(&mut service, store, json!({"op":"open","owner":4}));
    let name = status["slot"].as_str().unwrap();
    let ticket = service.unlock(store, name.into(), secret(), true, 4);
    assert_eq!(wait(&mut service, store, ticket)["state"], "unlocked");
    let generation = service.handle(store, "allowed", &raw).parse::<u64>().unwrap();
    assert_ne!(generation, 0);
    let mut data: Value = serde_json::from_str(&raw).unwrap();
    data["generation"] = json!(generation);
    assert_eq!(work(&mut service, store, data.clone())["saved"], true);
    let mut settings = json!({"op":"settings","owner":4,"settings":{"paused":true,"days":90,"excluded":[]}});
    assert_eq!(work(&mut service, store, settings.clone())["count"], 1);
    assert_eq!(service.handle(store, "allowed", &raw), "0");
    settings["settings"]["paused"] = json!(false);
    work(&mut service, store, settings);
    assert_eq!(work(&mut service, store, data)["ok"], false);
    let query = json!({"op":"query","text":"kelp","owner":4});
    assert_eq!(work(&mut service, store, query.clone())["items"][0]["kind"], "page");
    assert_eq!(work(&mut service, store, json!({"op":"lock","owner":7}))["ok"], false);
    assert_eq!(
        work(&mut service, store, json!({"op":"lock","owner":4}))["state"],
        "locked"
    );
    assert_eq!(work(&mut service, store, query.clone())["items"], json!([]));
    work(&mut service, store, json!({"op":"clear","owner":4,"confirm":true}));
    let ticket = service.unlock(store, name.into(), secret(), false, 4);
    assert_eq!(wait(&mut service, store, ticket)["count"], 0);
    assert_eq!(work(&mut service, store, query)["items"], json!([]));
    service.handle(store, "shutdown", "null");
}
