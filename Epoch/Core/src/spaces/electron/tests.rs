/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;
use std::fs;

struct Scratch(Store);
impl Scratch {
    fn new() -> Self {
        Self(Store::new(
            std::env::temp_dir().join(format!("epoch-session-import-{}", uid())),
        ))
    }
}
impl Drop for Scratch {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(self.0.root());
    }
}

fn window() -> Value {
    json!({
        "tabs":[
            {"url":"epoch://dashboard","active":true},
            {"url":"https://harbour.test/left","group":0,"fileRoots":["/not-approved"]},
            {"url":"file:///local/example","group":0},
            {"url":"https://harbour.test/start","pinned":true},
            {"url":"https://harbour.test/right#data","active":true,"group":0},
            {"url":"https://harbour.test/left","group":0},
            {"url":"https://harbour.test/private","private":true},
            {"url":"https://harbour.test/temporary","temporary":true},
            {"url":"https://harbour.test/map?token=redacted"},
            {"url":"https://accounts.google.com/"},
            {"url":"https://harbour.test/login"},
            {"url":"https://a:b@harbour.test/wrong"}
        ],
        "groups":[{"name":"Harbour","color":"#5aa9e6","collapsed":true}],
        "splits":[{"a":2,"b":4,"ratio":0.1},{"a":4,"b":1,"ratio":0.627},{"a":1,"b":5}]
    })
}

#[test]
fn separate_windows_keep_focus_pins_folds_and_reversed_splits_after_filtering() -> io::Result<()> {
    let source = Scratch::new();
    let dst = Scratch::new();
    let names = json!({"v":1,"spaces":[{"id":"sea","name":"Expedition 🏝️"}]});
    let raw = json!({"v":2,"current":"sea","spaces":{"sea":window()},
        "windows":[{"current":"sea","spaces":{"sea":window()}},{"private":true,"spaces":{"sea":window()}}]});
    source.0.write_json(FILE, &names)?;
    source.0.write_json("session.json", &raw)?;
    let incoming = Incoming::scan(&source.0, "home");
    assert_eq!(incoming.counts(), (2, 6));
    assert_eq!(incoming.skipped, 18);
    let mut spaces = Spaces::default();
    assert_eq!(spaces.call(&dst.0, "list", &json!({}))?["total"], 0);
    assert!(!dst.0.resolve(FILE)?.exists());
    let saved = spaces.import(&dst.0, &incoming)?;
    assert_eq!(saved["spaces"], 2);
    assert_eq!(saved["spaceTabs"], 6);
    assert_eq!(spaces.call(&dst.0, "list", &json!({}))?["total"], 2);
    let parsed = Catalog::read(&dst.0)?;
    assert_eq!(parsed.spaces[0].name, "Expedition 🏝️");
    assert_eq!(parsed.spaces[1].name, "Expedition 🏝️ · 2");
    let tabs = &parsed.spaces[0].pages;
    assert!(tabs.tabs[0].pinned);
    assert_eq!(tabs.focus, 2);
    assert_eq!(tabs.tabs[tabs.focus].url, "https://harbour.test/right#data");
    assert_eq!(
        tabs.splits,
        vec![Pair {
            left: 2,
            right: 1,
            ratio: 627
        }]
    );
    assert_eq!(tabs.groups[0].slots, vec![1, 2]);
    assert_eq!(tabs.groups[0].color, 1);
    assert!(tabs.groups[0].folded);
    let bytes = fs::read_to_string(dst.0.resolve(FILE)?)?;
    assert!(!bytes.contains("fileRoots") && !bytes.contains("redacted") && !bytes.contains("login"));
    assert_eq!(source.0.read_json("session.json")?, Some(raw));
    assert_eq!(source.0.read_json(FILE)?, Some(names));
    Ok(())
}

#[test]
fn the_same_source_never_overwrites_a_space_even_after_rename_or_a_focus_change() -> io::Result<()> {
    let source = Scratch::new();
    let dst = Scratch::new();
    let mut raw = json!({"v":2,"spaces":{"work":window()}});
    source.0.write_json("session.json", &raw)?;
    let import = Incoming::scan(&source.0, "fixture");
    let mut spaces = Spaces::default();
    spaces.import(&dst.0, &import)?;
    let mut catalog = Catalog::read(&dst.0)?;
    catalog.spaces[0].name = "Edited here".into();
    catalog.spaces[0].revision = uid();
    catalog.write(&dst.0)?;
    let original = fs::read(dst.0.resolve(FILE)?)?;
    raw["spaces"]["work"]["tabs"][1]["active"] = json!(true);
    raw["spaces"]["work"]["tabs"][4]["active"] = json!(false);
    source.0.write_json("session.json", &raw)?;
    let again = Incoming::scan(&source.0, "fixture");
    assert_eq!(spaces.import(&dst.0, &again)?["existingSpaces"], 1);
    assert_eq!(fs::read(dst.0.resolve(FILE)?)?, original);
    raw["spaces"]["work"]["tabs"][1]["url"] = json!("https://example.test/a/new/source");
    source.0.write_json("session.json", &raw)?;
    let changed = Incoming::scan(&source.0, "fixture");
    assert_eq!(spaces.import(&dst.0, &changed)?["spaces"], 1);
    let result = Catalog::read(&dst.0)?;
    assert_eq!(result.spaces[0].name, "Edited here");
    assert_eq!(result.spaces[1].name, "work");
    Ok(())
}

#[test]
fn five_hundred_tabs_fit_four_parts_without_orphaning_a_split_at_the_boundary() -> io::Result<()> {
    let source = Scratch::new();
    let tabs = (0..500)
        .map(|i| json!({"url":format!("https://example.test/{i}"),"active":i==128}))
        .collect::<Vec<_>>();
    let name = "海🌊".repeat(8);
    source
        .0
        .write_json(FILE, &json!({"v":1,"spaces":[{"id":"tides","name":name}]}))?;
    source.0.write_json(
        "session.json",
        &json!({"v":2,"spaces":{"tides":{"tabs":tabs,"splits":[{"a":127,"b":128,"ratio":0.7}]}}}),
    )?;
    let incoming = Incoming::scan(&source.0, "fixture");
    assert_eq!(incoming.counts(), (4, 500));
    assert_eq!(incoming.layouts[0].pages.tabs.len(), 127);
    let part = &incoming.layouts[1].pages;
    assert_eq!(part.focus, 1);
    assert_eq!(
        part.splits,
        vec![Pair {
            left: 0,
            right: 1,
            ratio: 700
        }]
    );
    let dst = Scratch::new();
    Spaces::default().import(&dst.0, &incoming)?;
    let saved = Catalog::read(&dst.0)?;
    assert_eq!(saved.spaces.len(), 4);
    assert_eq!(saved.spaces[0].name, name);
    assert!(saved.spaces[3].name.ends_with(" · 4"));
    assert!(saved.spaces.iter().all(|s| s.name.encode_utf16().count() <= 24));
    Ok(())
}

#[test]
fn damaged_or_unavailable_metadata_does_not_spoil_other_imports_or_reveal_a_grant() -> io::Result<()> {
    let source = Scratch::new();
    source.0.write_bytes_no_backup("session.json", b"{")?;
    let invalid = Incoming::scan(&source.0, "legacy");
    assert!(invalid.warning && invalid.layouts.is_empty());
    source.0.write_bytes_no_backup(FILE, b"{")?;
    source
        .0
        .write_json("session.json", &json!({"v":2,"spaces":{"work":window()}}))?;
    let recovered = Incoming::scan(&source.0, "legacy");
    assert!(recovered.warning);
    assert_eq!(recovered.layouts[0].name, "work");
    source.0.write_json(
        "session.json",
        &json!({"v":1,"tabs":[{"url":"file:///tmp/a","fileRoots":["/tmp"]},{"url":"https://tide.test/"}]}),
    )?;
    let v1 = Incoming::scan(&source.0, "legacy");
    assert_eq!(v1.counts(), (1, 1));
    let full = Scratch::new();
    let mut store = Spaces::default();
    let mut catalog = Catalog::read(&full.0)?;
    for i in 0..MAX_SPACES {
        catalog.spaces.push(Space {
            id: uid(),
            revision: uid(),
            at: 0,
            name: format!("Local {i}"),
            color: "amber".into(),
            pages: Tabs::default(),
        });
    }
    catalog.write(&full.0)?;
    assert_eq!(store.import(&full.0, &v1)?["overflowTabs"], 1);
    assert_eq!(Catalog::read(&full.0)?.spaces.len(), MAX_SPACES);
    Ok(())
}

#[cfg(unix)]
#[test]
fn a_linked_session_file_is_never_an_import_source() -> io::Result<()> {
    let source = Scratch::new();
    source
        .0
        .write_json("other.json", &json!({"v":1,"tabs":[{"url":"https://harbour.test/"}]}))?;
    std::os::unix::fs::symlink("other.json", source.0.root().join("session.json"))?;
    let result = Incoming::scan(&source.0, "legacy");
    assert!(result.warning && result.layouts.is_empty());
    Ok(())
}
