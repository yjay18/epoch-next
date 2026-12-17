/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

fn q() -> Value {
    json!({"active":2,"selected":[],"strip":{"count":9,"pinned":1,"private":false,"hidden":[4,5],
        "pairs":[{"left":7,"right":1,"ratio":390}]}, "pages":[0,1,2,6,7],"loaded":[0,2,7]})
}
fn call(op: &str, q: &Value) -> Value {
    plan(op, &q.to_string()).unwrap()
}

#[test]
fn command_click_toggles_a_unit_and_never_forgets_the_anchor() {
    let mut r = q();
    r["slot"] = json!(7);
    let s = call("pick", &r);
    assert_eq!(s["picked"], json!([1, 2, 7]));
    r["selected"] = s["picked"].clone();
    r["slot"] = json!(2);
    assert_eq!(call("pick", &r), s);
    r["slot"] = json!(1);
    assert_eq!(call("pick", &r)["picked"], json!([]));
    r["slot"] = json!(4);
    assert!(plan("pick", &r.to_string()).is_none());
    r["slot"] = json!(9);
    assert!(plan("pick", &r.to_string()).is_none());
}

#[test]
fn range_replaces_the_set_skips_folded_tabs_and_includes_both_panes() {
    let mut r = q();
    r["selected"] = json!([0, 2, 8]);
    r["slot"] = json!(6);
    r["range"] = json!(true);
    assert_eq!(call("pick", &r)["picked"], json!([2, 3, 6]));
    r["slot"] = json!(0);
    assert_eq!(call("pick", &r)["picked"], json!([0, 1, 2, 7]));
    r["slot"] = json!(2);
    assert_eq!(call("pick", &r)["picked"], json!([]));
}

#[test]
fn menu_distinguishes_pages_and_protects_pins_and_private_windows() {
    let mut r = q();
    r["selected"] = json!([0, 2, 3, 6]);
    r["muted"] = json!([2, 6]);
    let menu = call("selection", &r);
    assert_eq!(menu["close"], json!([2, 3, 6]));
    assert_eq!(menu["bookmark"], json!([0, 2, 6]));
    assert_eq!(menu["group"], menu["close"]);
    assert_eq!(menu["pin"], true);
    assert_eq!(menu["mute"], true);
    assert_eq!(menu["afterClose"], 0);
    assert_eq!(menu["afterMove"], 7);
    r["muted"] = json!([0, 2, 6]);
    r["strip"]["private"] = json!(true);
    let guest = call("selection", &r);
    for field in ["bookmark", "group", "split", "afterMove", "compare"] {
        assert!(guest.get(field).is_none());
    }
    assert_eq!(guest["mute"], false);
    assert_eq!(guest["close"], json!([2, 3, 6]));
    r["destination"] = json!({"count":1,"pinned":0,"private":false});
    assert!(plan("transfer", &r.to_string()).is_none());
}

#[test]
fn compare_requires_two_to_four_awake_web_tabs_in_one_regular_window() {
    let mut r = q();
    r["selected"] = json!([0, 2]);
    assert_eq!(call("selection", &r)["compare"], json!([0, 2]));
    r["selected"] = json!([0, 2, 6]);
    assert!(call("selection", &r)["compare"].is_null());
    r["loaded"] = json!([0, 1, 2, 6, 7]);
    assert_eq!(call("selection", &r)["compare"], r["selected"]);
    r["selected"] = r["loaded"].clone();
    assert!(call("selection", &r)["compare"].is_null());
    r["selected"] = json!([0, 2, 3]);
    assert!(call("selection", &r)["compare"].is_null());
    r["selected"] = json!([0, 2]);
    r["strip"]["private"] = json!(true);
    assert!(call("selection", &r)["compare"].is_null());
}

#[test]
fn transfers_keep_both_windows_groups_pins_orientation_and_exact_focus() {
    let mut r = q();
    r["selected"] = json!([0, 1, 2, 7]);
    r["strip"]["groups"] = json!([{"name":"Fieldwork","color":3,"slots":[1,2,6,7]}]);
    r["destination"] = json!({"count":4,"pinned":1,"private":false,
          "pairs":[{"left":1,"right":2,"ratio":440}],"groups":[{"name":"Weather","color":5,"slots":[1,2],"folded":true}]});
    r["drop"] = json!(2);
    let plan = call("transfer", &r);
    assert_eq!(plan["after"], 3);
    assert_eq!(plan["focus"], 4);
    assert_eq!(plan["positions"], json!([1, 3, 4, 5]));
    assert_eq!(
        plan["pairs"],
        json!([{"left":2,"right":6,"ratio":440},{"left":5,"right":3,"ratio":390}])
    );
    assert_eq!(plan["groups"][0]["slots"], json!([2, 6]));
    assert_eq!(plan["groups"][0]["folded"], true);
    assert_eq!(plan["groups"][1]["slots"], json!([3, 4, 5]));
    r["destination"]["private"] = json!(true);
    assert!(super::plan("transfer", &r.to_string()).is_none());
}

#[test]
fn every_insertion_edge_preserves_membership_and_order_on_both_sides_of_the_pin_boundary() {
    for from in [0, 2, 7] {
        let moving = if from == 0 { vec![0] } else { vec![1, 2, 7] };
        for edge in 0..=9 {
            let mut r = q();
            r["selected"] = json!([0, 1, 2, 7]);
            r["drop"] = json!(edge);
            r["slot"] = json!(from);
            let order: Vec<usize> = serde_json::from_value(call("reorder", &r)["order"].take()).unwrap();
            assert_eq!(order[0], 0);
            let start = order.iter().position(|v| *v == moving[0]).unwrap();
            assert_eq!(&order[start..start + moving.len()], &moving);
            assert!(
                order
                    .iter()
                    .filter(|v| !moving.contains(v))
                    .copied()
                    .eq((0..9).filter(|v| !moving.contains(v)))
            );
        }
    }
}

#[test]
fn no_stale_or_partial_pairs_wake_or_close_an_unselected_tab() {
    for invalid in [
        json!([1, 2]),
        json!([7, 2]),
        json!([1, 7]),
        json!([2, 4, 5]),
        json!([2]),
        json!([2, 2]),
        json!([2, 10]),
    ] {
        let mut r = q();
        r["selected"] = invalid;
        assert!(plan("selection", &r.to_string()).is_none());
    }
    let mut r = q();
    r["selected"] = json!([2, 6]);
    assert!(call("selection", &r).get("split").is_none());
    r["loaded"] = json!([0, 2, 6, 7]);
    assert_eq!(call("selection", &r)["split"], json!([2, 6]));
    r["strip"]["pairs"] = json!([{"left":7,"right":1,"ratio":524},{"left":1,"right":3,"ratio":450}]);
    assert!(plan("selection", &r.to_string()).is_none());
}
