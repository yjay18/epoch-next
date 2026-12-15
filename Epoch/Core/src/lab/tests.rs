/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

use super::*;
use std::fs;
use std::path::PathBuf;

struct Fixture {
    engine: Engine,
    root: PathBuf,
}
impl Drop for Fixture {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.root);
    }
}
impl Fixture {
    fn new() -> Self {
        let root = std::env::temp_dir().join(format!("epoch-lab-{}", id()));
        fs::create_dir(&root).unwrap();
        Self {
            engine: Engine::new(Store::new(root.join("profile")), Boards::default()),
            root,
        }
    }
    fn call(&mut self, method: &str, data: &Value) -> Value {
        let v = self.engine.call(method, data).unwrap();
        assert_eq!(v["ok"], true);
        v
    }
    fn create(&mut self, name: &str, text: &str) -> Value {
        self.call("create", &json!({"name":name,"text":text}))["file"].clone()
    }
    fn profile_file(&self, item: &Value) -> PathBuf {
        self.engine
            .store
            .root()
            .join("Lab/Files")
            .join(format!("{}.epochfile", item["id"].as_str().unwrap()))
    }
}

#[test]
fn quoted_csv_tsv_and_json_keep_the_original_data_and_check_width() {
    let raw = "\u{feff}Name,Total,Extra\r\n\"Pier, north\",\"€1,215.25\",\"She said \"\"go\"\".\"\r\n\
        \"São\nJorge\",\"−€10.5\",\r\n";
    let t = Table::parse("csv", raw).unwrap();
    assert_eq!(t.columns[0].name, "Name");
    assert_eq!(t.rows[0], ["Pier, north", "€1,215.25", "She said \"go\"."]);
    assert_eq!(t.rows[1], ["São\nJorge", "−€10.5", ""]);
    assert_eq!(t.columns[2].missing, 1);
    let t = Table::parse("tsv", "City\tWater\rFaro\t19.25 m\rBraga\t-2.75 m\r").unwrap();
    assert_eq!(t.columns[1].values, [Some(19.25), Some(-2.75)]);
    let t = Table::parse(
        "json",
        r#"[{"Place":"A","Total":1},{"Other":true,"Place":"B","Total":null}]"#,
    )
    .unwrap();
    assert_eq!(t.rows[0], ["", "A", "1"]);
    assert_eq!(t.rows[1], ["true", "B", ""]);
    assert_eq!(t.columns[2].values, [Some(1.), None]);
    for raw in [
        "a,b\n1",
        "a,b\n1,2,\n",
        r#"a,b
"missing,10"#,
        "name,NAME\nx,2",
        ",number\nx,2",
        "a,b\r\n\"cell\"x,2",
        "a,b\nab\"cd,2",
    ] {
        assert!(Table::parse("csv", raw).is_err(), "{raw:?}");
    }
    for raw in [r#"{"a":2}"#, "[]", r#"[{"a":1},2]"#] {
        assert!(Table::parse("json", raw).is_err());
    }
    assert!(Table::parse("csv", &format!("Name\n{}", "a".repeat(17_000))).is_err());
    assert!(Table::parse("csv", &format!("Name\n{}", "a\n".repeat(50_001))).is_err());
}

#[test]
fn local_recipes_counts_missing_values_ties_median_and_compensated_sums() {
    let t = Table::parse("csv", "Station,Trips\nWest,3\nEast,8\nWest,2\nEast,5\nEast,\nSouth,2\n").unwrap();
    for (task, expected) in [
        ("sum trips by station", 20.),
        ("mean Trips", 4.),
        ("count by Station", 6.),
        ("median Trips", 3.),
        ("max Trips", 8.),
        ("min Trips", 2.),
    ] {
        let result = t.query(&t.suggestion(task)).unwrap();
        assert_eq!(result["stats"]["total"], json!(expected));
        assert_eq!(result["stats"]["matches"], 6);
        assert_eq!(
            result["stats"]["missing"],
            if task.starts_with("count") { 0 } else { 1 }
        );
    }
    let mut group = t.suggestion("chart average Trips by Station");
    let result = t.query(&group).unwrap();
    assert_eq!(result["stats"]["points"][0]["name"], "East");
    assert_eq!(result["stats"]["points"][0]["value"], 6.5);
    assert_eq!(result["stats"]["points"][0]["samples"], 2);
    group["recipe"]["op"] = json!("median");
    group["recipe"]["filter"] = json!("wesT");
    assert_eq!(t.query(&group).unwrap()["stats"]["total"], 2.5);
    group["recipe"]["filter"] = json!("missing");
    assert!(t.query(&group).unwrap()["stats"]["total"].is_null());
    let t = Table::parse("csv", "Value\n1e15\n0.03\n-1e15").unwrap();
    assert_eq!(t.query(&t.suggestion("sum Value")).unwrap()["stats"]["display"], "0.03");
    assert!(t.suggestion("average unknown")["advice"].is_string());
    assert!(t.suggestion("run a program")["advice"].is_string());
}

#[test]
fn data_pages_are_bounded_numeric_sort_is_stable_and_mixed_units_are_not_summed() {
    let t = Table::parse(
        "csv",
        "Code,Level,Total\n0021,2 m,€2\n0041,10 ft,€10\n0032,13 m,€10\n0009,4 m,\n",
    )
    .unwrap();
    assert!(t.columns[..2].iter().all(|c| c.units.is_none()));
    let mut args = t.suggestion("sum Total");
    args["order"] = json!("Total");
    args["desc"] = json!(true);
    let answer = t.query(&args).unwrap();
    assert_eq!(answer["stats"]["display"], "€22");
    let indices: Vec<_> = answer["rows"]
        .as_array()
        .unwrap()
        .iter()
        .map(|r| r["index"].as_u64().unwrap())
        .collect();
    assert_eq!(indices, [2, 3, 1, 4]);
    args["recipe"]["measure"] = json!("Level");
    assert!(t.query(&args).unwrap()["warning"].is_string());
    let mut raw = String::from("Title,Value\n");
    for i in 0..133 {
        raw.push_str(&format!("{},{i}\n", "æ".repeat(160)));
    }
    let table = Table::parse("csv", &raw).unwrap();
    let mut req = table.suggestion("max Value");
    let view = table.query(&req).unwrap();
    assert_eq!(view["pages"], 4);
    assert_eq!(view["rows"].as_array().unwrap().len(), 40);
    assert!(view["rows"][0]["cells"][0].as_str().unwrap().ends_with('…'));
    req["page"] = json!(999);
    let end = table.query(&req).unwrap();
    assert_eq!(end["rows"].as_array().unwrap().len(), 13);
    assert_eq!(end["start"], 120);
}

#[test]
fn files_survive_restart_and_edits_require_the_version_that_was_opened() {
    let mut f = Fixture::new();
    let initial = f.call("list", &Value::Null);
    assert_eq!(initial["files"], json!([]));
    assert!(!f.engine.store.root().exists());
    let mut first = f.create("Weather.md", "Rain.");
    let path = f.profile_file(&first);
    assert!(path.is_file());
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        assert_eq!(fs::metadata(&path).unwrap().permissions().mode() & 0o777, 0o600);
    }
    assert!(
        f.engine
            .call("create", &json!({"name":"weather.MD","text":"other"}))
            .is_err()
    );
    first["text"] = json!("Clear.");
    let mut newer = f.call("save", &first)["file"].clone();
    assert!(f.engine.call("save", &first).is_err());
    assert!(f.engine.call("trash", &first).is_err());
    newer["folder"] = json!("Walks");
    newer["name"] = json!("Trail.md");
    let renamed = f.call("rename", &newer)["file"].clone();
    assert_eq!(renamed["id"], first["id"]);
    f.engine = Engine::new(f.engine.store.clone(), Boards::default());
    let loaded = f.call("open", &renamed);
    assert_eq!(loaded["text"], "Clear.");
    assert_eq!(loaded["file"]["folder"], "Walks");
    let mut removed = f.call("trash", &renamed)["file"].clone();
    assert!(f.engine.call("open", &removed).is_err());
    assert!(f.engine.call("erase", &removed).is_err());
    let restored = f.call("restore", &removed)["file"].clone();
    assert_eq!(f.call("read", &restored)["text"], "Clear.");
    removed = f.call("trash", &restored)["file"].clone();
    removed["confirm"] = json!("Trail.md");
    f.call("erase", &removed);
    assert!(!path.exists());
}

#[test]
fn owner_chooses_paths_and_import_and_export_preserve_bytes_while_bad_files_stay_untouched() {
    let mut f = Fixture::new();
    let source = f.root.join("Table.csv");
    let raw = "\u{feff}Title,Number\r\nNorth,2\r\n";
    fs::write(&source, raw).unwrap();
    let mut entry = f.call("import", &json!({"path":source}))["file"].clone();
    assert!(!entry.to_string().contains(f.root.to_str().unwrap()));
    let dest = f.root.join("Output.csv");
    entry["destination"] = json!(dest);
    f.call("export", &entry);
    assert_eq!(fs::read(&dest).unwrap(), raw.as_bytes());
    entry["destination"] = json!(f.root.join("wrong.command"));
    assert!(f.engine.call("export", &entry).is_err());
    entry["destination"] = json!(f.engine.store.root().join("Table.csv"));
    assert!(f.engine.call("export", &entry).is_err());
    for name in [
        "malware.js",
        "empty",
        ".dotfile",
        "../table.csv",
        "A:sub.csv",
        "hi\u{202e}.txt",
        "x.png",
    ] {
        assert!(f.engine.call("create", &json!({"text":"test","name":name})).is_err());
    }
    let record = f.profile_file(&entry);
    let mut bytes = fs::read(&record).unwrap();
    *bytes.last_mut().unwrap() = b'!';
    fs::write(&record, &bytes).unwrap();
    assert!(f.engine.call("open", &entry).is_err());
    entry["text"] = json!("change");
    assert!(f.engine.call("save", &entry).is_err());
    assert_eq!(fs::read(record).unwrap(), bytes);
    assert_eq!(fs::read(source).unwrap(), raw.as_bytes());
}

#[test]
fn pin_refreshes_atomically_and_preserves_a_measurement_when_the_units_change() {
    let mut f = Fixture::new();
    let mut entry = f.create(
        "Trip data.csv",
        "Station,Trips,Description\nNorth,6 km,local\nEast,4 km,private text\nWest,8 km,private text",
    );
    let board = f.call("boards", &json!({}))["boards"][0].clone();
    assert_eq!(board["id"], "work");
    entry["board"] = board["id"].clone();
    entry["boardRev"] = json!("not the latest");
    entry["label"] = json!("Local distance");
    entry["recipe"] = json!({"op":"sum","measure":"Trips","group":"Station","filter":"private text","line":false});
    assert!(f.engine.call("pin", &entry).is_err());
    entry["boardRev"] = board["revision"].clone();
    let result = f.call("pin", &entry);
    assert_eq!(f.engine.cached.as_ref().unwrap().rev, result["file"]["rev"]);
    assert_eq!(result["board"], "work");
    assert_eq!(result["warning"], Value::Null);
    let list = |f: &mut Fixture| f.call("insights", &json!({"board":"work"}))["items"].clone();
    let charts = list(&mut f);
    assert_eq!(charts[0]["stats"]["total"], 12.0);
    assert_eq!(charts[0]["filtered"], true);
    assert_eq!(charts[0]["stats"]["display"], "12 km");
    assert!(charts[0].get("recipe").is_none());
    assert!(!charts.to_string().contains("private text"));
    assert!(
        f.call("insights", &json!({"board":"studio"}))["items"]
            .as_array()
            .unwrap()
            .is_empty()
    );
    assert_ne!(f.call("boards", &json!({}))["boards"][0]["revision"], board["revision"]);
    let mut file = result["file"].clone();
    file["text"] = json!("Station,Trips,Description\nWest,17 km,private text");
    let mut changed = f.call("save", &file)["file"].clone();
    assert_eq!(list(&mut f)[0]["stats"]["display"], "17 km");
    changed["text"] = json!("Station,Trips,Description\nWest,24 kg,private text");
    let mut switched = f.call("save", &changed)["file"].clone();
    let snapshot = list(&mut f);
    assert_eq!(snapshot[0]["stats"]["display"], "17 km");
    assert_eq!(snapshot[0]["stale"], true);
    switched["text"] = json!("Station,Trips,Description\nWest,21 km,private text");
    let fresh = f.call("save", &switched)["file"].clone();
    assert_eq!(list(&mut f)[0]["stale"], false);
    assert_eq!(list(&mut f)[0]["stats"]["display"], "21 km");
    let trashed = f.call("trash", &fresh)["file"].clone();
    assert_eq!(list(&mut f), json!([]));
    let mut restored = f.call("restore", &trashed)["file"].clone();
    assert_eq!(list(&mut f)[0]["id"], charts[0]["id"]);
    restored["pin"] = charts[0]["id"].clone();
    f.call("unpin", &restored);
    assert_eq!(list(&mut f), json!([]));
}

#[test]
fn drafts_leave_no_text_in_suggestions_and_only_unlock_once() {
    let f = Fixture::new();
    let mut service = Service::default();
    let mut call = |method: &str, data: Value| -> Value {
        serde_json::from_str(
            &service
                .call(
                    Some(&f.engine.store),
                    f.engine.boards.clone(),
                    method,
                    &data.to_string(),
                )
                .raw,
        )
        .unwrap()
    };
    let input = "/lab line sum Trips by Month";
    let suggestions = crate::bar::suggestions(input, false, false, 8).unwrap();
    assert_eq!(suggestions[0]["command"], "/lab");
    assert_eq!(suggestions[0]["draft"], true);
    assert!(!suggestions.to_string().contains("Trips"));
    assert_eq!(crate::bar::suggestions(input, true, false, 8), Some(json!([])));
    assert_eq!(crate::bar::suggestions("/files", true, true, 8), Some(json!([])));
    let route = call("prepare", json!({"input":input}));
    let url = route["url"].as_str().unwrap();
    assert!(!url.contains("Trips"));
    let token = url.strip_prefix("about:files#request=").unwrap();
    assert!(valid_id(token));
    assert_eq!(
        call("takeDraft", json!({"token":token}))["task"],
        "line sum Trips by Month"
    );
    assert_eq!(call("takeDraft", json!({"token":token}))["ok"], false);
    assert_eq!(
        call("prepare", json!({"input":format!("/lab {}","a".repeat(257))}))["ok"],
        false
    );
    assert_eq!(call("prepare", json!({"input":"/lab"}))["url"], "about:files#lab");
    assert!(!f.engine.store.root().exists());
}

#[test]
fn one_lazy_worker_bound_to_the_profile_returns_results_exactly_once() {
    use std::time::{Duration, Instant};
    let f = Fixture::new();
    let mut service = Service::default();
    let mut call = |method: &str, data: Value| -> (Value, bool) {
        let reply = service.call(
            Some(&f.engine.store),
            f.engine.boards.clone(),
            method,
            &data.to_string(),
        );
        (serde_json::from_str(&reply.raw).unwrap(), reply.changed)
    };
    let attempts = |call: &mut dyn FnMut(&str, Value) -> (Value, bool), job: Value| {
        let ticket = call("submit", job).0["ticket"].clone();
        assert!(ticket.is_u64());
        let start = Instant::now();
        loop {
            let (reply, changed) = call("poll", ticket.clone());
            if reply["pending"] != true {
                assert_eq!(call("poll", ticket).0["ok"], false);
                break (reply, changed);
            }
            assert!(start.elapsed() < Duration::from_secs(8));
            std::thread::yield_now();
        }
    };
    let (result, changed) = attempts(&mut call, json!({"op":"sample","data":{}}));
    assert!(changed);
    let mut file = result["file"].clone();
    file["task"] = json!("sum Trips by Station");
    let (result, changed) = attempts(&mut call, json!({"op":"open","data":file}));
    assert!(!changed);
    assert_eq!(result["schema"]["rows"], 18);
    assert_eq!(result["analysis"]["stats"]["total"], 1018.0);
    assert_eq!(result["analysis"]["stats"]["groups"], 3);
    assert_eq!(result["analysis"]["stats"]["points"][0]["name"], "Harbour");
    assert_eq!(result["analysis"]["stats"]["points"][0]["value"], 459.0);
    for _ in 0..8 {
        assert!(call("submit", json!({"op":"list","data":{}})).0["ticket"].is_u64());
    }
    assert_eq!(call("submit", json!({"op":"list","data":{}})).0["ok"], false);
    call("shutdown", json!({}));
    let (saved, _) = attempts(&mut call, json!({"op":"list","data":{}}));
    assert_eq!(saved["files"][0]["name"], "Coastal trips.csv");
    call("shutdown", json!({}));
}

#[test]
#[cfg(unix)]
fn workspace_links_are_neither_read_nor_replaced() {
    let mut f = Fixture::new();
    let mut entry = f.create("Report.md", "First");
    let path = f.profile_file(&entry);
    let external = f.root.join("outside.txt");
    fs::rename(&path, &external).unwrap();
    let original = fs::read(&external).unwrap();
    entry["text"] = json!("Second");
    for symlink in [false, true] {
        if symlink {
            std::os::unix::fs::symlink(&external, &path).unwrap();
        } else {
            fs::hard_link(&external, &path).unwrap();
        }
        assert_eq!(f.call("list", &json!({}))["unreadable"], 1);
        assert!(f.engine.call("open", &entry).is_err());
        assert!(f.engine.call("save", &entry).is_err());
        assert!(f.engine.call("trash", &entry).is_err());
        assert_eq!(fs::read(&external).unwrap(), original);
        fs::remove_file(&path).unwrap();
    }
}

#[test]
fn query_cost_on_a_full_table() {
    if std::env::var_os("EPOCH_LAB_BENCH").is_none() {
        return;
    }
    use std::fmt::Write as _;
    use std::time::Instant;
    let mut f = Fixture::new();
    let mut bytes = String::from("Station,Trips,Hours\n");
    for i in 0..50000 {
        writeln!(&mut bytes, "Pier {},{},{}", i % 12, i % 98, i % 24).unwrap();
    }
    let mut item = f.create("Trips.csv", &bytes);
    item["task"] = json!("sum Trips by Station");
    let before = Instant::now();
    let open = f.call("open", &item);
    let first = before.elapsed();
    assert_eq!(open["schema"]["rows"], 50000);
    item["recipe"] = open["analysis"]["recipe"].clone();
    let mut timings = Vec::new();
    for i in 0..100 {
        item["recipe"]["filter"] = json!(["Pier 1", "Pier", "Pier 8", ""][i % 4]);
        let before = Instant::now();
        let data = f.call("query", &item);
        timings.push(before.elapsed());
        assert_eq!(data["rows"].as_array().unwrap().len(), 40);
        assert!(data["stats"]["total"].as_f64().unwrap() > 0.);
    }
    timings.sort();
    eprintln!(
        "50,000 rows ({} bytes), open + parse + first chart {:?}, 100 subsequent Rust filters + group + first page p50 {:?} p95 {:?}",
        bytes.len(),
        first,
        timings[49],
        timings[94]
    );
}

#[test]
fn signed_plots_share_zero_and_retain_true_spacing_in_both_surfaces() {
    let table = Table::parse("csv", "Month,Balance\nNov,-10\nDec,0\nJan,30").unwrap();
    let result = table.query(&table.suggestion("line sum Balance by Month")).unwrap();
    assert_eq!(result["plot"]["zero"], 250);
    let p = &result["plot"]["points"];
    assert_eq!(p[0], json!({"x":0,"y":1000,"negative":true,"left":0,"width":250}));
    assert_eq!(p[1], json!({"x":500,"y":750,"negative":false,"left":250,"width":0}));
    assert_eq!(p[2], json!({"x":1000,"y":0,"negative":false,"left":250,"width":750}));
    let single = Table::parse("csv", "Name,Total\nOne,0").unwrap();
    let result = single.query(&single.suggestion("sum Total by Name")).unwrap();
    assert_eq!(result["plot"]["points"][0]["width"], 0);
    assert_eq!(result["plot"]["points"][0]["x"], 500);
}

#[test]
fn signed_currency_is_a_value_and_formulas_are_text() {
    let table = Table::parse(
        "csv",
        "Month,Balance,Forecast\nJan,-€4000,=1\nFeb,(€5000),=2\nMar,€-3000,=3\nApr,€600,=4",
    )
    .unwrap();
    let totals = table.query(&table.suggestion("sum Balance by Month")).unwrap();
    assert_eq!(totals["stats"]["total"], -11400.);
    assert_eq!(totals["stats"]["display"], "€-11,400");
    assert_eq!(totals["stats"]["points"][0]["name"], "Apr");
    assert!(table.columns[2].units.is_none());
    let partial = Table::parse("csv", "Total\n.25\n-.5\n+1.").unwrap();
    assert_eq!(
        partial.query(&partial.suggestion("sum Total")).unwrap()["stats"]["total"],
        0.75
    );
    for unclear in ["=$300", "+-100", "-€-15", "(12", "(12-)", "<12", "(−2)"] {
        let t = Table::parse("csv", &format!("Total\n{unclear}")).unwrap();
        assert!(t.columns[0].units.is_none(), "{unclear}");
    }
}

#[test]
fn reads_migrates_and_erases_legacy_dotfile() {
    let mut f = Fixture::new();
    let created = f.create("Field.csv", "Name,Value\nNorth,4\n");
    let epoch_path = f.profile_file(&created);
    let legacy_path = epoch_path.with_extension("dotfile");
    fs::rename(&epoch_path, &legacy_path).unwrap();

    let reopened = Engine::new(Store::new(f.engine.store.root()), f.engine.boards.clone());
    assert_eq!(reopened.call("list", &json!({}))["items"].as_array().unwrap().len(), 1);
    let opened = f.call("open", &created);
    assert!(opened["file"]["text"].as_str().unwrap().contains("North,4"));

    let mut update = created.clone();
    update["text"] = json!("Name,Value\nSouth,9\n");
    let saved = f.call("save", &update)["file"].clone();
    assert!(epoch_path.is_file());
    assert!(!legacy_path.exists());

    let orphan = f.create("Erase.csv", "A\n1\n");
    let orphan_epoch = f.profile_file(&orphan);
    let orphan_legacy = orphan_epoch.with_extension("dotfile");
    fs::rename(&orphan_epoch, &orphan_legacy).unwrap();
    let trashed = f.call("trash", &orphan)["file"].clone();
    f.call("erase", &json!({"id":trashed["id"],"confirm":saved["name"].as_str().map(|_| "Erase.csv").unwrap()}));
    assert!(!orphan_legacy.exists());
}
