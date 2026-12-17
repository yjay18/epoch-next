/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

#[test]
fn short_sources_leave_more_room_for_long_ones_in_either_order() {
    for flip in [false, true] {
        let mut parts = vec![
            Part::new("Tab".into(), "海".repeat(21000), false).unwrap(),
            Part::new("Note".into(), "Short line".into(), false).unwrap(),
            Part::new("Saved article".into(), "ü".repeat(22000), false).unwrap(),
        ];
        if flip {
            parts.reverse();
        }
        let context = compose(parts, 17).unwrap();
        assert!(context.partial);
        assert!(context.text.len() <= MAX_CONTEXT && context.text.len() > MAX_CONTEXT - 8);
        assert!(context.text.contains("Short line"));
        assert!(context.text.contains(&"海".repeat(4000)));
        assert!(context.text.contains(&"ü".repeat(6000)));
    }
}

#[test]
fn picker_expires_without_creating_profile_files() {
    let store = Store::new(std::env::temp_dir().join(format!("epoch-pick-{}", id())));
    let mut chat = Chat::default();
    let mut p = json!({"owner":1,"private":false,"tabs":[]});
    p["ticket"] = chat.pick(&store, "sourceStart", &p).unwrap()["ticket"].clone();
    chat.picker.as_mut().unwrap().started -= VALID_FOR;
    assert!(chat.pick(&store, "sourcePoll", &p).is_err());
    assert!(chat.picker.is_none());
    assert!(!store.root().exists());
}

#[test]
fn library_picker_excludes_drawing_only_notes() {
    let store = Store::new(std::env::temp_dir().join(format!("epoch-lib-{}", id())));
    let regular = crate::notes::call(
        &store,
        "create",
        &json!({"title":"Field study","markdown":"Notes text"}),
    )
    .unwrap()["doc"]
        .clone();
    crate::notes::call(
        &store,
        "create",
        &json!({"title":"Sketch","kind":"drawing","markdown":"![](epoch-draw:1122334455667788)"}),
    )
    .unwrap();
    let mut catalog = Catalog::default();
    let stop = std::sync::atomic::AtomicBool::new(false);
    library::collect(&mut catalog, &store, &stop).unwrap();
    assert_eq!(catalog.rows.len(), 1);
    assert_eq!(catalog.rows[0].title, "Field study");
    let _ = regular;
    let _ = std::fs::remove_dir_all(store.root());
}

#[test]
fn picker_lists_account_tabs_but_excludes_bank_sites_while_compare_refuses_both() {
    let account_row = json!({"view":1,"url":"https://example.test/billing","title":"Monthly statement"});
    let bank_row = json!({"view":2,"url":"https://my.chase.com/overview","title":"Accounts"});
    let pay_host_row = json!({"view":3,"url":"https://pay.example.test/checkout","title":"Checkout"});
    let p = json!({
        "owner": 1,
        "private": false,
        "tabs": [account_row, bank_row, pay_host_row]
    });
    let catalog = Catalog::new(&p).unwrap();
    let tab_titles: Vec<&str> = catalog.rows.iter().map(|r| r.title.as_str()).collect();
    assert_eq!(tab_titles, vec!["Monthly statement"]);
    match &catalog.rows[0].item {
        Item::Tab(candidate) => assert!(candidate.account),
        _ => panic!("expected tab candidate"),
    }
    assert!(Candidate::new(&account_row).is_none());
    assert!(Candidate::new(&bank_row).is_none());
    assert!(Candidate::new(&pay_host_row).is_none());
}
