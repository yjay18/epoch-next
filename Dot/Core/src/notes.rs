use crate::storage::Store;
use serde_json::{Value, json};
use std::io;
use std::time::{SystemTime, UNIX_EPOCH};

fn invalid(message: &str) -> io::Error {
    io::Error::new(io::ErrorKind::InvalidInput, message)
}

fn name(value: &Value, limit: usize) -> io::Result<&str> {
    let name = value.as_str().unwrap_or_default().trim();
    if name.is_empty()
        || matches!(name, "." | "..")
        || name.contains(['/', '\\', '\0'])
        || name.chars().any(char::is_control)
        || name.encode_utf16().count() > limit
    {
        return Err(invalid("Invalid name"));
    }
    Ok(name)
}

fn valid_id(id: &str) -> bool {
    id.len() == 16 && id.bytes().all(|c| c.is_ascii_digit() || (b'a'..=b'f').contains(&c))
}

fn path(id: &Value) -> io::Result<String> {
    let id = id
        .as_str()
        .filter(|id| valid_id(id))
        .ok_or_else(|| invalid("Invalid note ID"))?;
    Ok(format!("docs/{id}.json"))
}

fn list(store: &Store) -> io::Result<Vec<Value>> {
    let entries = match std::fs::read_dir(store.resolve("docs")?) {
        Ok(entries) => entries,
        Err(error) if error.kind() == io::ErrorKind::NotFound => return Ok(Vec::new()),
        Err(error) => return Err(error),
    };
    let mut docs = Vec::new();
    for entry in entries {
        let entry = entry?;
        let file = entry.file_name();
        let Some(id) = file
            .to_str()
            .and_then(|file| file.strip_suffix(".json"))
            .filter(|id| valid_id(id))
        else {
            continue;
        };
        if let Some(doc) = store.read_json(&path(&json!(id))?)? {
            if doc["id"] == id && doc["deletedAt"].is_null() {
                docs.push(doc);
            }
        }
    }
    docs.sort_by_key(|doc| std::cmp::Reverse(doc["updatedAt"].as_u64().unwrap_or_default()));
    Ok(docs)
}

fn save(store: &Store, doc: &Value) -> io::Result<()> {
    store.write_json(&path(&doc["id"])?, doc)
}

fn placement(item: &mut Value, key: &str, parent: &Value, order: &Value) {
    if item[key] != *parent {
        item[key] = parent.clone();
        item["placementVersion"] = json!(item["placementVersion"].as_u64().unwrap_or_default().saturating_add(1));
    }
    if order.is_i64() {
        item["order"] = order.clone();
    }
}

fn check_folder(folders: &[Value], parent: &Value, id: &Value) -> io::Result<()> {
    let mut ancestor = parent;
    for _ in 0..8 {
        if ancestor.is_null() {
            return Ok(());
        }
        if ancestor == id {
            break;
        }
        ancestor = &folders
            .iter()
            .find(|f| f["id"] == *ancestor)
            .ok_or_else(|| invalid("Folder not found"))?["parentId"];
    }
    Err(invalid("Invalid folder nesting"))
}

// A batch contains placement metadata only. Replay it before serving any request,
// so retrying after an interrupted write cannot overwrite note text or history.
const PENDING: &str = "docs/pending-placement.json";

fn finish_placement(store: &Store, batch: &Value) -> io::Result<()> {
    for entry in batch["docs"]
        .as_array()
        .ok_or_else(|| invalid("Invalid pending placement"))?
    {
        let file = path(&entry["id"])?;
        let mut doc = store
            .read_json(&file)?
            .ok_or_else(|| invalid("Missing note in pending placement"))?;
        if ["folderId", "placementVersion", "order"]
            .iter()
            .any(|key| doc[*key] != entry[*key])
        {
            for key in ["folderId", "placementVersion", "order"] {
                doc[key] = entry[key].clone();
            }
            save(store, &doc)?;
        }
    }
    if let Some(tree) = batch.get("tree") {
        store.write_json("docs/folders.json", tree)?;
    }
    store.remove(PENDING)
}

fn placement_record(doc: &Value) -> Value {
    json!({"id":doc["id"], "folderId":doc["folderId"], "placementVersion":doc["placementVersion"], "order":doc["order"]})
}

pub fn call(store: &Store, method: &str, p: &Value) -> io::Result<Value> {
    if let Some(batch) = store.read_json(PENDING)? {
        finish_placement(store, &batch)?;
    }
    if !p.is_null() && !p.is_object() {
        return Err(invalid("Invalid Notes request"));
    }
    if let Some(order) = p.get("order")
        && order.as_u64().is_none_or(|n| n > 9_007_199_254_740_991)
    {
        return Err(invalid("Invalid order"));
    }
    if let Some(query) = p.get("query")
        && query.as_str().is_none_or(|s| s.encode_utf16().count() > 200)
    {
        return Err(invalid("Invalid search"));
    }
    let mut pending_docs = Vec::new();
    let mut tree = match store.read_json("docs/folders.json")? {
        Some(tree) => tree,
        None if store.resolve("docs/folders.json")?.try_exists()? => return Err(invalid("Cannot read Notes folders")),
        None => json!({
            "folders": [], "preferences": {"autoSort": false, "collapsed": [], "sidebarHidden": false, "width": 260, "sort": "updated"}
        }),
    };
    let folders = tree
        .get_mut("folders")
        .and_then(Value::as_array_mut)
        .ok_or_else(|| invalid("Invalid folder list"))?;
    let now = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64;
    let id = &p["id"];
    let mut reply = json!({"ok": true});
    match method {
        "workspace" => {}
        "preferences" => {
            if p.get("width").is_some_and(|v| !v.is_u64())
                || p.get("sort")
                    .is_some_and(|v| !matches!(v.as_str(), Some("updated" | "manual")))
                || p.get("collapsed").is_some_and(|v| {
                    v.as_array()
                        .is_none_or(|a| a.len() > 500 || !a.iter().all(|v| v.as_str().is_some_and(valid_id)))
                })
            {
                return Err(invalid("Invalid Notes preferences"));
            }
            for key in ["autoSort", "sidebarHidden"] {
                if p.get(key).is_some_and(|v| !v.is_boolean()) {
                    return Err(invalid("Invalid Notes preference"));
                }
                if p[key].is_boolean() {
                    tree["preferences"][key] = p[key].clone();
                }
            }
            if let Some(width) = p["width"].as_u64() {
                tree["preferences"]["width"] = json!(width.clamp(200, 420));
            }
            if matches!(p["sort"].as_str(), Some("updated" | "manual")) {
                tree["preferences"]["sort"] = p["sort"].clone();
            }
            if let Some(ids) = p["collapsed"].as_array() {
                tree["preferences"]["collapsed"] = json!(
                    ids.iter()
                        .take(500)
                        .filter(|id| id.as_str().is_some_and(valid_id))
                        .collect::<Vec<_>>()
                );
            }
        }
        "list" => {
            let query = p["query"].as_str().unwrap_or_default().to_lowercase();
            let docs: Vec<_> = list(store)?
                .into_iter()
                .filter_map(|mut doc| {
                    if !doc["title"].as_str()?.to_lowercase().contains(&query) {
                        return None;
                    }
                    let fields = doc.as_object_mut()?;
                    for field in ["markdown", "revisions", "folderSuggestion"] {
                        fields.remove(field);
                    }
                    doc["pinned"] = json!(false);
                    Some(doc)
                })
                .collect();
            reply["docs"] = json!(docs);
        }
        "create" => {
            check_folder(folders, &p["folderId"], &Value::Null)?;
            let docs = list(store)?;
            if docs.len() >= 1000 {
                return Err(invalid("Notes is full"));
            }
            let title = name(&p["title"], 200)?;
            let markdown = markdown(&p["markdown"])?;
            let mut candidate = now;
            let id = loop {
                let id = json!(format!("{candidate:016x}"));
                if !store.resolve(&path(&id)?)?.try_exists()? {
                    break id;
                }
                candidate += 1;
            };
            let doc = json!({"id": id, "title": title, "markdown": markdown, "by": "owner",
                "createdAt": now, "updatedAt": now, "folderId": p["folderId"], "placementVersion": 0,
                "order": next_order(&docs), "pinned": false, "revisions": []});
            save(store, &doc)?;
            reply["doc"] = doc;
        }
        "get" | "update" | "restore" | "move" | "order" | "delete" => {
            let file = path(id)?;
            let doc = store
                .read_json(&file)?
                .filter(|d| d["id"] == *id && d["deletedAt"].is_null());
            let Some(mut doc) = doc else {
                return Ok(json!({"ok":false,"error":"missing","message":"Note was deleted"}));
            };
            match method {
                "get" => reply["canSave"] = json!(true),
                "delete" => {
                    if p["expected"] != doc["updatedAt"] {
                        return Ok(
                            json!({"ok":false, "error":"conflict", "message":"Note changed. Review it before deleting"}),
                        );
                    }
                    store.remove(&file)?;
                    return Ok(reply);
                }
                "move" | "order" => {
                    check_placement(&doc, p)?;
                    let parent = if method == "move" {
                        p["folderId"].clone()
                    } else {
                        doc["folderId"].clone()
                    };
                    check_folder(folders, &parent, &Value::Null)?;
                    placement(&mut doc, "folderId", &parent, &p["order"]);
                    save(store, &doc)?;
                }
                _ => {
                    if doc["updatedAt"] != p["expected"] {
                        return Ok(
                            json!({"ok": false, "error": "conflict", "message": "Note changed. Your edits are kept"}),
                        );
                    }
                    let source = if method == "restore" {
                        let index = p["index"].as_u64().ok_or_else(|| invalid("Invalid version"))? as usize;
                        doc["revisions"]
                            .get(index)
                            .cloned()
                            .ok_or_else(|| invalid("Version not found"))?
                    } else {
                        p.clone()
                    };
                    let title = name(source.get("title").unwrap_or(&doc["title"]), 200)?.to_owned();
                    let markdown = markdown(source.get("markdown").unwrap_or(&doc["markdown"]))?.to_owned();
                    if doc["title"] != title || doc["markdown"] != markdown {
                        let old = json!({"title": doc["title"], "markdown": doc["markdown"], "at": doc["updatedAt"], "by": doc["by"]});
                        let mut revisions = doc["revisions"].as_array().cloned().unwrap_or_default();
                        if let [.., a, b] = revisions.as_slice()
                            && a["by"] == old["by"]
                            && b["by"] == old["by"]
                            && b["at"]
                                .as_u64()
                                .unwrap_or_default()
                                .saturating_sub(a["at"].as_u64().unwrap_or_default())
                                < 600_000
                        {
                            revisions.pop();
                        }
                        revisions.push(old);
                        if revisions.len() > 30 {
                            revisions.drain(..revisions.len() - 30);
                        }
                        doc["revisions"] = json!(revisions);
                        doc["title"] = json!(title);
                        doc["markdown"] = json!(markdown);
                        doc["updatedAt"] =
                            json!(now.max(doc["updatedAt"].as_u64().unwrap_or_default().saturating_add(1)));
                        save(store, &doc)?;
                    }
                }
            }
            reply["doc"] = doc;
        }
        "folder-create" | "folder-update" => {
            let creating = method == "folder-create";
            let index = folders.iter().position(|f| f["id"] == *id);
            let mut folder = if creating {
                if folders.len() >= 500 {
                    return Err(invalid("Too many folders"));
                }
                let folder_id = (now..)
                    .map(|n| format!("{n:016x}"))
                    .find(|candidate| !folders.iter().any(|f| f["id"] == candidate.as_str()))
                    .unwrap();
                json!({"id": folder_id, "parentId": p["parentId"], "name": "", "createdAt": now,
                    "order": next_order(folders), "placementVersion": 0})
            } else {
                folders
                    .get(index.ok_or_else(|| invalid("Folder not found"))?)
                    .unwrap()
                    .clone()
            };
            check_placement(&folder, p)?;
            let parent = p.get("parentId").unwrap_or(&folder["parentId"]).clone();
            check_folder(folders, &parent, &folder["id"])?;
            let title = name(p.get("name").unwrap_or(&folder["name"]), 100)?.to_owned();
            if folders.iter().any(|f| {
                f["id"] != folder["id"]
                    && f["parentId"] == parent
                    && f["name"]
                        .as_str()
                        .is_some_and(|s| s.to_lowercase() == title.to_lowercase())
            }) {
                return Err(invalid("A folder already has that name"));
            }
            placement(&mut folder, "parentId", &parent, &p["order"]);
            folder["name"] = json!(title);
            if creating {
                folders.push(folder.clone());
            } else if let Some(index) = index {
                folders[index] = folder.clone();
            }
            reply["folder"] = folder;
        }
        "folder-delete" => {
            let index = folders
                .iter()
                .position(|f| f["id"] == *id)
                .ok_or_else(|| invalid("Folder not found"))?;
            let parent = folders[index]["parentId"].clone();
            for mut doc in list(store)?.into_iter().filter(|doc| doc["folderId"] == *id) {
                placement(&mut doc, "folderId", &parent, &Value::Null);
                pending_docs.push(placement_record(&doc));
            }
            folders.remove(index);
            for index in 0..folders.len() {
                if folders[index]["parentId"] != *id {
                    continue;
                }
                let base = folders[index]["name"].as_str().unwrap_or("Folder").to_owned();
                let mut title = base.clone();
                let mut suffix = 2;
                while folders.iter().any(|f| {
                    f["parentId"] == parent
                        && f["name"]
                            .as_str()
                            .is_some_and(|s| s.to_lowercase() == title.to_lowercase())
                }) {
                    title = format!("{base} ({suffix})");
                    suffix += 1;
                }
                placement(&mut folders[index], "parentId", &parent, &Value::Null);
                folders[index]["name"] = json!(title);
            }
        }
        "reorder" => {
            let ids = p["ids"].as_array().ok_or_else(|| invalid("Invalid order"))?;
            let parent = &p["parentId"];
            let is_doc = match p["kind"].as_str() {
                Some("doc") => true,
                Some("folder") => false,
                _ => return Err(invalid("Invalid order")),
            };
            if ids.is_empty() || ids.len() > if is_doc { 1000 } else { 500 } {
                return Err(invalid("Invalid order"));
            }
            let mut docs = if is_doc { list(store)? } else { Vec::new() };
            check_folder(folders, parent, &Value::Null)?;
            let items = if is_doc { &mut docs } else { folders };
            let key = if is_doc { "folderId" } else { "parentId" };
            if items
                .iter()
                .any(|item| item[key] == *parent && !ids.contains(&item["id"]))
            {
                return Err(invalid("Folder contents changed"));
            }
            let mut seen = std::collections::HashSet::new();
            for (order, id) in ids.iter().enumerate() {
                if !seen.insert(id) {
                    return Err(invalid("Duplicate item"));
                }
                let key = if is_doc { "folderId" } else { "parentId" };
                let item = items
                    .iter_mut()
                    .find(|item| item["id"] == *id)
                    .ok_or_else(|| invalid("Item is no longer in this folder"))?;
                placement(item, key, parent, &json!(order));
            }
            if is_doc {
                for doc in docs.iter().filter(|doc| seen.contains(&doc["id"])) {
                    pending_docs.push(placement_record(doc));
                }
            }
        }
        _ => return Err(invalid("Unknown Notes method")),
    }
    if matches!(
        method,
        "preferences" | "folder-create" | "folder-update" | "folder-delete"
    ) || (method == "reorder" && p["kind"] == "folder")
    {
        let folders = tree["folders"].as_array().unwrap();
        for folder in folders {
            check_folder(folders, &folder["parentId"], &folder["id"])?;
        }
        if pending_docs.is_empty() {
            store.write_json("docs/folders.json", &tree)?;
        } else {
            let batch = json!({"docs":pending_docs,"tree":tree});
            store.write_json(PENDING, &batch)?;
            finish_placement(store, &batch)?;
        }
    } else if !pending_docs.is_empty() {
        let batch = json!({"docs":pending_docs});
        store.write_json(PENDING, &batch)?;
        finish_placement(store, &batch)?;
    }
    if matches!(method, "workspace" | "preferences") {
        reply["folders"] = tree["folders"].clone();
        reply["preferences"] = tree["preferences"].clone();
        reply["canMeetings"] = json!(false);
    }
    Ok(reply)
}

fn next_order(items: &[Value]) -> i64 {
    items
        .iter()
        .filter_map(|item| item["order"].as_i64())
        .max()
        .unwrap_or(-1)
        .saturating_add(1)
}

fn markdown(value: &Value) -> io::Result<&str> {
    value
        .as_str()
        .filter(|s| !s.contains('\0') && s.len() <= 1024 * 1024)
        .ok_or_else(|| invalid("Invalid Markdown"))
}

fn check_placement(item: &Value, p: &Value) -> io::Result<()> {
    if p.get("expectedPlacement")
        .is_some_and(|v| *v != item["placementVersion"])
        || p.get("expectedFolder").is_some_and(|v| *v != item["folderId"])
    {
        return Err(invalid("Item has moved"));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn notes_round_trip_and_conflicts() {
        let path = std::env::temp_dir().join(format!("dot-notes-{}", std::process::id()));
        std::fs::create_dir(&path).unwrap();
        let store = Store::new(&path);
        let run = |method, data| call(&store, method, &data).unwrap();
        let folder = run("folder-create", json!({"name":"Work"}))["folder"]["id"].clone();
        let child = run("folder-create", json!({"name":"Drafts", "parentId":folder}))["folder"]["id"].clone();
        assert_eq!(
            run("folder-update", json!({"id":child,"name":"Archive","parentId":null}))["folder"]["name"],
            "Archive"
        );
        let created = run("create", json!({"title":"Untitled","markdown":"","folderId":folder}));
        let id = &created["doc"]["id"];
        let expected = &created["doc"]["updatedAt"];
        let updated = run(
            "update",
            json!({"id":id,"expected":expected,"title":"Project","markdown":"# Design"}),
        );
        let conflict = run("update", json!({"id":id,"expected":expected,"markdown":"stale"}));
        assert_eq!(conflict["error"], "conflict");
        let reopened = Store::new(&path);
        let loaded = call(&reopened, "get", &json!({"id":id})).unwrap();
        assert_eq!(loaded["doc"]["markdown"], "# Design");
        assert_eq!(loaded["doc"]["revisions"][0]["title"], "Untitled");
        assert_eq!(
            run(
                "restore",
                json!({"id":id,"index":0,"expected":updated["doc"]["updatedAt"]})
            )["doc"]["markdown"],
            ""
        );
        assert_eq!(
            run("preferences", json!({"sort":"manual"}))["preferences"]["sort"],
            "manual"
        );
        assert_eq!(run("move", json!({"id":id,"folderId":child}))["doc"]["folderId"], child);
        run("reorder", json!({"kind":"doc","ids":[id],"parentId":child}));
        assert_eq!(run("get", json!({"id":id}))["doc"]["order"], 0);
        let blocked_backup = path.join("docs/folders.json.bak.3");
        std::fs::remove_file(&blocked_backup).unwrap();
        std::fs::create_dir(&blocked_backup).unwrap();
        assert!(call(&store, "folder-delete", &json!({"id":child})).is_err());
        assert!(store.read_json(PENDING).unwrap().is_some());
        std::fs::remove_dir(&blocked_backup).unwrap();
        let recovered_tree = call(&Store::new(&path), "workspace", &json!({})).unwrap();
        assert!(
            !recovered_tree["folders"]
                .as_array()
                .unwrap()
                .iter()
                .any(|f| f["id"] == child)
        );
        assert!(run("get", json!({"id":id}))["doc"]["folderId"].is_null());
        let batch = json!({"docs":[{"id":id,"folderId":folder,"order":42,"placementVersion":8}]});
        store.write_json(PENDING, &batch).unwrap();
        let recovered = call(&Store::new(&path), "get", &json!({"id":id})).unwrap();
        assert_eq!(recovered["doc"]["order"], 42);
        assert_eq!(recovered["doc"]["folderId"], folder);
        assert!(store.read_json(PENDING).unwrap().is_none());
        assert_eq!(run("delete", json!({"id":id,"expected":expected}))["error"], "conflict");
        run("delete", json!({"id":id,"expected":recovered["doc"]["updatedAt"]}));
        assert_eq!(
            run("update", json!({"id":id,"expected":expected,"markdown":"local"}))["error"],
            "missing"
        );
        assert_eq!(run("list", json!(null))["docs"], json!([]));
        for unsafe_name in ["", "..", "/", "/tmp/other", "a/b", "a\\b"] {
            assert!(call(&store, "create", &json!({"title":unsafe_name,"markdown":""})).is_err());
            assert!(call(&store, "folder-create", &json!({"name":unsafe_name})).is_err());
            assert!(call(&store, "get", &json!({"id":unsafe_name})).is_err());
        }
        std::fs::write(path.join("docs/folders.json"), b"{").unwrap();
        assert!(call(&store, "folder-create", &json!({"name":"Other"})).is_err());
        assert_eq!(std::fs::read(path.join("docs/folders.json")).unwrap(), b"{");
        std::fs::remove_dir_all(path).unwrap();
    }
}
