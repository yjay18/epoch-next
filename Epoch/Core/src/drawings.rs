/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{notes, notes_image, storage::Store};
use base64::{Engine, engine::general_purpose::STANDARD};
use serde_json::{Value, json};
use std::{
    io,
    time::{SystemTime, UNIX_EPOCH},
};

pub const MAIN: &str = "ca11ab1e00000000";
const BOARDS: &str = "b0a4d5b0a4d50000";
const PENDING: &str = "docs/drawings/pending-save.json";
const LIMIT: usize = 4 * 1024 * 1024;

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, message)
}

pub fn path(id: &Value) -> io::Result<String> {
    let id = id
        .as_str()
        .filter(|id| id.len() == 16 && id.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b)))
        .ok_or_else(|| invalid("Invalid drawing ID"))?;
    Ok(format!("docs/drawings/{id}.json"))
}

pub fn load(store: &Store, id: &Value) -> io::Result<Value> {
    let file = path(id)?;
    let valid = |d: &Value| d["id"] == *id && d["updatedAt"].is_u64()
        && d["scene"]["elements"].is_array();
    if let Some(record) = store.read_json(&file)?.filter(valid) {
        return Ok(record);
    }
    if store.resolve(&file)?.is_file() {
        for index in 1..=store.max_backups() {
            if let Some(record) = store.read_json(&format!("{file}.bak.{index}"))?.filter(valid) {
                store.write_json_with(&file, &record, |_| false)?;
                return Ok(record);
            }
        }
    }
    Err(invalid("Drawing not found"))
}

fn now() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64
}

pub fn create(store: &Store, id: &Value) -> io::Result<Value> {
    let file = path(id)?;
    if store.resolve(&file)?.try_exists()? {
        return load(store, id);
    }
    let at = now();
    let drawing = json!({"id": id, "createdAt": at, "updatedAt": at, "scene": {"v":2,"paper":"white","elements":[]}});
    store.write_json(&file, &drawing)?;
    Ok(drawing)
}

pub fn list(store: &Store) -> io::Result<Vec<Value>> {
    let entries = match std::fs::read_dir(store.resolve("docs/drawings")?) {
        Ok(entries) => entries,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(error) => return Err(error),
    };
    let mut drawings = Vec::new();
    for entry in entries {
        let name = entry?.file_name();
        if let Some(id) = name.to_str().and_then(|name| name.strip_suffix(".json")) {
            let id = json!(id);
            if path(&id).is_ok() {
                drawings.push(load(store, &id)?);
            }
        }
    }
    drawings.sort_by_key(|d| std::cmp::Reverse(d["updatedAt"].as_u64()));
    Ok(drawings)
}

fn number(value: &Value, min: f64, max: f64) -> bool {
    value.as_f64().is_some_and(|n| (min..=max).contains(&n))
}

fn element_id(value: &Value) -> Option<&str> {
    value
        .as_str()
        .filter(|id| id.len() == 8 && id.bytes().all(|b| b.is_ascii_digit() || b.is_ascii_lowercase()))
}

fn valid_card(card: &Value) -> bool {
    let text_ok = |field: &str, max| card.get(field).is_none_or(|value|
        value.as_str().is_some_and(|s| s.encode_utf16().count() <= max && !s.contains('\0')));
    card["title"].is_string() && text_ok("title", 200) && text_ok("sub", 400)
        && card.get("shot").is_none_or(|value| value.as_str()
            .and_then(notes::strip_asset_prefix).is_some_and(notes::valid_asset))
        && match card["kind"].as_str() {
            Some("draw" | "note") => path(&card["id"]).is_ok(),
            Some("link" | "clip") => card["url"].as_str().is_some_and(|url|
                url.encode_utf16().count() <= 2048 && url.split_once("://").is_some_and(|(scheme, _)|
                    scheme.eq_ignore_ascii_case("https") || scheme.eq_ignore_ascii_case("http"))
                    && !url.chars().any(char::is_control)),
            _ => false,
        }
}

pub(crate) fn check_elements(value: &Value) -> io::Result<()> {
    let elements = value
        .as_array()
        .filter(|e| e.len() <= 5000)
        .ok_or_else(|| invalid("Invalid drawing elements"))?;
    let mut ids = std::collections::HashSet::new();
    for element in elements {
        let kind = element["type"].as_str().unwrap_or_default();
        let id = element_id(&element["id"]);
        let bounded = |key: &str, low, high| element.get(key).is_none_or(|value| number(value, low, high));
        if id.is_none()
            || !ids.insert(id)
            || !matches!(
                kind,
                "pen"
                    | "line"
                    | "arrow"
                    | "text"
                    | "image"
                    | "card"
                    | "rect"
                    | "ellipse"
                    | "diamond"
                    | "triangle"
                    | "hexagon"
                    | "star"
                    | "cloud"
                    | "pill"
                    | "para"
                    | "document"
                    | "cylinder"
                    | "sticky"
                    | "frame"
            )
            || !["x", "y"].iter().all(|key| number(&element[*key], -1e9, 1e9))
            || !["w", "h"].iter().all(|key| number(&element[*key], 0., 1e9))
            || !bounded("k", 1e-9, 1e9)
            || !bounded("size", 1e-7, 1e9)
            || !bounded("op", 0.05, 1.)
            || !bounded("r", -std::f64::consts::PI, std::f64::consts::PI)
            || element.get("text").is_some_and(|v| {
                v.as_str()
                    .is_none_or(|s| s.encode_utf16().count() > 5000 || s.contains('\0'))
            })
            || kind == "text" && element["text"].as_str().is_none_or(str::is_empty)
            || kind == "image"
                && !element["ref"]
                    .as_str()
                    .and_then(notes::strip_asset_prefix)
                    .is_some_and(notes::valid_asset)
            || kind == "card" && !valid_card(&element["card"])
            || ["a", "b", "g"]
                .iter()
                .any(|key| element.get(key).is_some_and(|v| element_id(v).is_none()))
        {
            return Err(invalid("Invalid drawing element"));
        }
        if matches!(kind, "pen" | "line" | "arrow") {
            let limits = if kind == "pen" { 2..=40000 } else { 4..=200 };
            if element["points"].as_array().is_none_or(|p| {
                !limits.contains(&p.len()) || p.len() % 2 != 0 || !p.iter().all(|n| number(n, -1e9, 1e9))
            }) {
                return Err(invalid("Invalid drawing points"));
            }
        }
    }
    Ok(())
}

pub const EXPORT_PNG_BYTES: usize = 48 * 1024 * 1024;

fn png(data: &str) -> io::Result<Vec<u8>> {
    png_with_limit(data, notes_image::MAX_BYTES)
}

pub(crate) fn png_with_limit(data: &str, limit: usize) -> io::Result<Vec<u8>> {
    let data = data
        .strip_prefix("data:image/png;base64,")
        .filter(|s| s.len() <= limit.div_ceil(3) * 4)
        .ok_or_else(|| invalid("Invalid PNG"))?;
    let bytes = STANDARD.decode(data).map_err(|_| invalid("Invalid PNG"))?;
    match notes_image::strip_with_limit(&bytes, limit)? {
        ("png", bytes) => Ok(bytes),
        _ => Err(invalid("Invalid PNG")),
    }
}

fn finish_save(store: &Store, pending: &Value) -> io::Result<()> {
    let drawing = &pending["drawing"];
    let file = path(&drawing["id"])?;
    let asset = drawing["preview"]
        .as_str()
        .and_then(notes::strip_asset_prefix)
        .filter(|s| notes::valid_asset(s) && s.ends_with(".png"))
        .ok_or_else(|| invalid("Invalid pending drawing preview"))?;
    let asset_path = format!("docs/assets/{asset}");
    if !store.resolve(&asset_path)?.is_file() {
        let bytes = png(pending["image"].as_str().unwrap_or_default())?;
        store.write_bytes_no_backup(&asset_path, &bytes)?;
    }
    if store.read_json(&file)?.as_ref() != Some(drawing) {
        store.write_json(&file, drawing)?;
    }
    store.remove(PENDING)
}

pub(crate) fn recover(store: &Store) -> io::Result<()> {
    match store.read_json(PENDING)? {
        Some(pending) => finish_save(store, &pending),
        None if store.resolve(PENDING)?.try_exists()? => Err(invalid("Cannot read pending drawing save")),
        None => Ok(()),
    }
}

pub(crate) fn title(store: &Store, id: &Value) -> io::Result<String> {
    Ok(notes::drawing_title(store, id)?.unwrap_or_else(|| {
        if id == MAIN {
            "Canvas"
        } else if id == BOARDS {
            "Boards"
        } else {
            "Drawing"
        }
        .into()
    }))
}

pub fn call(store: &Store, method: &str, p: &Value) -> io::Result<Value> {
    notes::recover(store)?;
    let id = &p["id"];
    let library = "docs/drawings/library.json";
    let mut reply = json!({"ok":true});
    match method {
        "get" => {
            let mut drawing = if id == MAIN {
                create(store, id)?
            } else {
                load(store, id)?
            };
            if drawing["scene"]["v"] == 1 && drawing["scene"]["paper"].is_null() {
                drawing["scene"]["paper"] = json!("look");
            }
            if let Some(title) = notes::drawing_title(store, id)? {
                reply["title"] = json!(title);
            }
            reply["drawing"] = drawing;
            reply["main"] = json!(id == MAIN);
            reply["board"] = json!(id == BOARDS);
            reply["symbols"] = serde_json::from_str(include_str!("draw-symbols.json"))?;
        }
        "create" => {
            let start = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap_or_default()
                .as_nanos() as u64;
            for sequence in start.. {
                let id = json!(format!("{sequence:016x}"));
                if !store.resolve(&path(&id)?)?.try_exists()? {
                    create(store, &id)?;
                    return Ok(json!({"ok":true,"id":id}));
                }
            }
        }
        "save" => {
            let mut drawing = load(store, id)?;
            if p["expected"] != drawing["updatedAt"] {
                return Ok(json!({"ok":false,"error":"conflict","message":"Drawing changed. Your edits are kept"}));
            }
            let scene = &p["scene"];
            check_elements(&scene["elements"])?;
            if !matches!(scene["v"].as_u64(), Some(1 | 2))
                || scene
                    .get("paper")
                    .is_some_and(|p| !matches!(p.as_str(), Some("white" | "look")))
            {
                return Err(invalid("Invalid drawing scene"));
            }
            for (key, dimensions) in [
                ("camera", &[("z", 1e-3, 1e5)][..]),
                ("cover", &[("w", 1e-12, 1e9), ("h", 1e-12, 1e9)][..]),
            ] {
                if let Some(bounds) = scene.get(key)
                    && (!number(&bounds["x"], -1e9, 1e9)
                        || !number(&bounds["y"], -1e9, 1e9)
                        || !dimensions
                            .iter()
                            .all(|(field, min, max)| number(&bounds[*field], *min, *max)))
                    {
                        return Err(invalid("Invalid drawing view"));
                    }
            }
            drawing["scene"] = scene.clone();
            if drawing["scene"]["paper"].is_null() {
                drawing["scene"]["paper"] = json!(if scene["v"] == 1 { "look" } else { "white" });
            }
            drawing["updatedAt"] =
                json!(now().max(drawing["updatedAt"].as_u64().unwrap_or_default().saturating_add(1)));
            if serde_json::to_vec(&drawing)?.len() > LIMIT {
                return Err(invalid("Drawing is too large"));
            }
            if let Some(preview) = p["preview"].as_str().filter(|s| !s.is_empty()) {
                png(preview)?;
                drawing["preview"] = json!(format!("epoch-asset:{}", notes::new_asset_name(store, "png")?));
                let pending = json!({"drawing":drawing,"image":preview});
                store.write_bytes_no_backup(PENDING, &serde_json::to_vec(&pending)?)?;
                finish_save(store, &pending)?;
            } else {
                store.write_json(&path(id)?, &drawing)?;
            }
            reply["updatedAt"] = drawing["updatedAt"].clone();
        }
        "list" | "card-sources" => {
            let mut rows = Vec::new();
            for drawing in list(store)? {
                let id = &drawing["id"];
                let title = title(store, id)?;
                rows.push(json!({"id":id, "ref":id, "preview":drawing["preview"], "paper":drawing["scene"]["paper"], "title":title}));
            }
            reply["drawings"] = json!(rows);
            if method == "card-sources" {
                let notes = notes::call(store, "list", &Value::Null)?;
                reply["notes"] = json!(
                    notes["docs"]
                        .as_array()
                        .into_iter()
                        .flatten()
                        .filter(|doc| doc["drawing"].is_null())
                        .map(|doc| json!({"ref":doc["id"], "title":doc["title"]}))
                        .collect::<Vec<_>>()
                );
                reply["tabs"] = json!([]);
            }
        }
        "card-add" => {
            let reference = &p["ref"];
            reply["card"] = match p["kind"].as_str() {
                Some("draw") => {
                    let drawing = load(store, reference)?;
                    let mut card =
                        json!({"kind":"draw","id":reference,"title":title(store, reference)?,"sub":"Drawing"});
                    if drawing["preview"].is_string() {
                        card["shot"] = drawing["preview"].clone();
                    }
                    card
                }
                Some("note") => {
                    let note = notes::call(store, "get", &json!({"id":reference}))?;
                    let doc = &note["doc"];
                    if doc.is_null() || doc["kind"] == "drawing" {
                        return Err(invalid("Note not found"));
                    }
                    json!({"kind":"note","id":reference,"title":doc["title"],
                        "sub":doc["markdown"].as_str().unwrap_or_default().chars().take(200).collect::<String>()})
                }
                _ => return Err(invalid("Invalid card source")),
            };
        }
        "library" => reply["library"] = store.read_json(library)?.unwrap_or_default()["items"].clone(),
        "library-save" => {
            let items = p["list"]
                .as_array()
                .filter(|items| items.len() <= 60)
                .ok_or_else(|| invalid("Invalid library"))?;
            for item in items {
                if item["name"].as_str().is_none_or(|s| s.encode_utf16().count() > 60)
                    || item["elements"].as_array().is_none_or(Vec::is_empty)
                {
                    return Err(invalid("Invalid library piece"));
                }
                check_elements(&item["elements"])?;
            }
            let record = json!({"v":1,"items":items});
            if serde_json::to_vec(&record)?.len() > LIMIT {
                return Err(invalid("Library is too large"));
            }
            store.write_json(library, &record)?;
        }
        "image-add" => {
            load(store, id)?;
            let bytes = p["bytes"].as_str().ok_or_else(|| invalid("Invalid image"))?;
            let bytes = STANDARD.decode(bytes).map_err(|_| invalid("Invalid image"))?;
            reply["reference"] = json!(notes::store_image(store, &bytes)?);
        }
        "export" => {
            load(store, id)?;
            let data = p["data"].as_str().ok_or_else(|| invalid("Invalid export data"))?;
            let bytes = match p["format"].as_str() {
                Some("png") => png_with_limit(data, EXPORT_PNG_BYTES)?,
                Some("svg") if data.starts_with("<svg ") && data.ends_with("</svg>") => data.as_bytes().to_vec(),
                Some("mermaid") => data.as_bytes().to_vec(),
                Some("excalidraw") if serde_json::from_str::<Value>(data).is_ok_and(|d| d["type"] == "excalidraw") => {
                    data.as_bytes().to_vec()
                }
                _ => return Err(invalid("Invalid drawing format")),
            };
            let destination = p["destination"]
                .as_str()
                .ok_or_else(|| invalid("Invalid destination"))?;
            let destination = std::path::Path::new(destination);
            let dir = destination
                .parent()
                .filter(|p| p.is_absolute())
                .ok_or_else(|| invalid("Invalid destination"))?;
            let file = destination
                .file_name()
                .and_then(|s| s.to_str())
                .ok_or_else(|| invalid("Invalid destination"))?;
            Store::new(dir).write_bytes_no_backup(file, &bytes)?;
        }
        _ => return Err(invalid("Unknown drawing request")),
    }
    Ok(reply)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn drawing_round_trip_and_exports() -> io::Result<()> {
        let dir = std::env::temp_dir().join(format!("epoch-drawing-test-{}-{}", std::process::id(), now()));
        let store = Store::new(&dir);
        let id = json!(MAIN);
        let drawing = create(&store, &id)?;
        let scene =
            json!({"v":2,"paper":"white","elements":[{"id":"aaaaaaaa","type":"rect","x":0,"y":0,"w":12,"h":12}]});
        let saved = call(
            &store,
            "save",
            &json!({"id":id,"scene":scene,"expected":drawing["updatedAt"]}),
        )?;
        assert_eq!(list(&store)?.len(), 1);
        assert_eq!(load(&store, &id)?["scene"], scene);
        assert_eq!(
            call(
                &store,
                "save",
                &json!({"id":id,"scene":scene,"expected":drawing["updatedAt"]})
            )?["error"],
            "conflict"
        );
        assert!(path(&json!("../other")).is_err());
        assert!(
            call(
                &store,
                "save",
                &json!({"id":id,"expected":saved["updatedAt"],"scene":{"v":2,"elements":vec![Value::Null;5001]}})
            )
            .is_err()
        );

        let library = json!([{"name":"Rect","elements":scene["elements"]}]);
        call(&store, "library-save", &json!({"list":library}))?;
        assert_eq!(call(&store, "library", &Value::Null)?["library"], library);
        let svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>";
        let destination = dir.join("drawing.svg");
        call(
            &store,
            "export",
            &json!({"id":id,"format":"svg","destination":destination,"data":svg}),
        )?;
        assert_eq!(std::fs::read_to_string(destination)?, svg);
        let png_url = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR4nGP4n2DwHwAGgAKP2S4NdgAAAABJRU5ErkJggg==";
        assert!(png_with_limit(png_url, 12).is_err());
        assert!(png_with_limit(png_url, EXPORT_PNG_BYTES).is_ok());
        let destination = dir.join("drawing.png");
        call(
            &store,
            "export",
            &json!({"id":id,"format":"png","destination":destination,"data":png_url}),
        )?;
        assert!(std::fs::read(destination)?.starts_with(b"\x89PNG\r\n\x1a\n"));

        let embedded = call(&store, "create", &Value::Null)?["id"].clone();
        let note = notes::call(
            &store,
            "create",
            &json!({"title":"Note","markdown":format!("![](epoch-draw:{})", embedded.as_str().unwrap())}),
        )?["doc"]
            .clone();
        let legacy_embedded = call(&store, "create", &Value::Null)?["id"].clone();
        let legacy_note = notes::call(
            &store,
            "create",
            &json!({"title":"Legacy note","markdown":format!("![](dot-draw:{})", legacy_embedded.as_str().unwrap())}),
        )?["doc"]
            .clone();
        let second_note = notes::call(
            &store, "create", &json!({"title":"Second note","markdown":note["markdown"]})
        )?["doc"].clone();
        notes::call(&store, "update", &json!({
            "id":second_note["id"], "expected":second_note["updatedAt"], "markdown":"Unlinked"
        }))?;
        assert!(load(&store, &embedded).is_ok());
        let file = store.resolve(&path(&embedded)?)?;
        let original = std::fs::read(&file)?;
        std::fs::remove_file(&file)?;
        std::fs::create_dir(&file)?;
        assert!(
            notes::call(
                &store,
                "update",
                &json!({"id":note["id"],"expected":note["updatedAt"],"markdown":"Removed drawing"}),
            )
            .is_err()
        );
        assert!(store.resolve("docs/pending-notes.json")?.try_exists()?);
        std::fs::remove_dir(&file)?;
        std::fs::write(&file, original)?;
        notes::call(&store, "workspace", &Value::Null)?;
        assert!(load(&store, &embedded).is_err());
        assert!(!store.resolve("docs/pending-notes.json")?.try_exists()?);

        let reference = notes::store_image(&store, &png(png_url)?)?;
        assert!(reference.starts_with("epoch-asset:"));
        let mut scene = scene;
        scene["elements"][0]["type"] = json!("image");
        scene["elements"][0]["ref"] = json!(reference);
        call(
            &store,
            "save",
            &json!({"id":id,"scene":scene,"expected":saved["updatedAt"]}),
        )?;
        assert!(valid_card(&json!({"kind":"link","title":"Site","url":"https://example.com","shot":reference.replacen("epoch-asset:", "dot-asset:", 1)})));
        assert!(notes::call(&store, "image-read", &json!({"reference":reference.replacen("epoch-asset:", "dot-asset:", 1)}))?["url"].is_string());
        assert!(load(&store, &legacy_embedded).is_ok());
        assert_eq!(legacy_note["title"], "Legacy note");
        let shared = notes::call(
            &store,
            "create",
            &json!({"title":"Image","markdown":format!("![]({reference})")}),
        )?["doc"]
            .clone();
        notes::call(
            &store,
            "delete",
            &json!({"id":shared["id"],"expected":shared["updatedAt"]}),
        )?;
        notes::call(&store, "hard-delete", &json!({"id":shared["id"],"confirmed":true}))?;
        assert!(notes::call(&store, "image-read", &json!({"reference":reference}))?["url"].is_string());
        let mut drawing = load(&store, &id)?;
        let name = notes::new_asset_name(&store, "png")?;
        drawing["preview"] = json!(format!("epoch-asset:{name}"));
        let pending = json!({"drawing":drawing,"image":png_url});
        store.write_json(PENDING, &pending)?;
        let asset_path = store.resolve(&format!("docs/assets/{name}"))?;
        std::fs::create_dir(&asset_path)?;
        // Emulate an interruption after the journal is durable and before the image can be installed.
        assert!(finish_save(&store, &pending).is_err());
        assert!(store.resolve(PENDING)?.try_exists()?);
        std::fs::remove_dir(&asset_path)?;
        assert_eq!(
            call(&store, "get", &json!({"id":id}))?["drawing"]["preview"],
            drawing["preview"]
        );
        assert!(asset_path.is_file());
        assert!(!store.resolve(PENDING)?.try_exists()?);
        let file = store.resolve(&path(&id)?)?;
        std::fs::write(&file, b"broken")?;
        assert_eq!(load(&store, &id)?["id"], id);
        assert!(store.resolve(&format!("{}.bad", path(&id)?))?.is_file());
        assert!(!valid_card(&json!({"kind":"link","title":"Site","url":"https://example.com","shot":"../image"})));
        std::fs::remove_dir_all(dir)
    }
}
