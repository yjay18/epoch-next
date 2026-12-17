/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use super::*;

fn tabs(ids: &[u64]) -> Value {
    Value::Array(
        ids.iter()
            .map(|&id| json!({"id":id,"pinned":id==1,"web":true}))
            .collect(),
    )
}

fn plan_input() -> Value {
    json!({"private":false,"tabs":tabs(&[1,2,3,4,5,6,7,8,9]),"selected":[3,4,6,7],
        "groups":[{"name":"Ferries","color":4,"folded":true,"slots":[2,3,4,5]},
           {"name":"Keep private","color":2,"slots":[7,8]}],
        "splits":[{"left":5,"right":3,"ratio":635},{"left":7,"right":8,"ratio":480}]})
}

fn reopen() -> Value {
    let saved = plan("archive", &plan_input().to_string()).unwrap();
    let record = saved["record"].as_str().unwrap();
    assert!(!record.contains("Keep private"));
    json!({"private":false,"original":true,"record":record,"returning":tabs(&[3,4,6,7]),
        "tabs":tabs(&[1,2,5,8,9]),
        "groups":[{"name":"Ferries","color":4,"folded":false,"slots":[2]},
          {"name":"Newer","color":6,"folded":false,"slots":[3,4]}],
        "splits":[{"left":3,"right":4,"ratio":625}]})
}

fn run(p: &Value) -> Value {
    plan("reopen", &p.to_string()).unwrap()
}

#[test]
fn restores_runs_around_unaffected_tabs_and_keeps_intervening_changes() {
    let request = reopen();
    let result = run(&request);
    assert_eq!(result["positions"], json!([2, 3, 5, 6]));
    assert_eq!(result["splits"], json!([{"left":5,"right":3,"ratio":635}]));
    assert_eq!(
        result["groups"][0],
        json!({"name":"Ferries","color":4,"folded":false,"slots":[2,3,4,5]})
    );
    assert_eq!(result["groups"][1]["slots"], json!([7, 8]));
    let saved: Value = serde_json::from_str(result["record"].as_str().unwrap()).unwrap();
    assert_eq!(saved["splits"][0]["ratio"], 625);
    assert_eq!(saved["splits"][0]["left"], 8);
    assert_eq!(saved["groups"][0]["slots"], json!([3, 4, 5, 6]));
}

#[test]
fn moves_missing_anchors_new_pins_and_other_windows_do_not_steal_groups() {
    let mut p = reopen();
    p["groups"][0]["name"] = json!("Renamed");
    let result = run(&p);
    assert_eq!(result["groups"][0]["name"], "Ferries");
    assert_eq!(result["groups"][0]["slots"], json!([2, 3, 5]));
    assert_eq!(result["groups"][1]["name"], "Renamed");
    assert_eq!(result["groups"][1]["slots"], json!([4]));
    p["tabs"] = tabs(&[1, 8, 9, 2, 5]);
    p["tabs"][1]["pinned"] = json!(true);
    p["splits"] = json!([]);
    p["groups"] = json!([]);
    assert_eq!(run(&p)["positions"], json!([4, 5, 7, 8]));
    p["tabs"] = tabs(&[5, 8, 9]);
    assert_eq!(run(&p)["positions"], json!([0, 1, 3, 4]));
    p["original"] = json!(false);
    assert_eq!(run(&p)["positions"], json!([3, 4, 5, 6]));
    p["returning"][1]["web"] = json!(false);
    assert_eq!(run(&p)["splits"], json!([]));
    p["record"] = json!("corrupt");
    let fallback = run(&p);
    assert_eq!(fallback["positions"], json!([3, 4, 5, 6]));
    assert_eq!(fallback["groups"], json!([]));
}

#[test]
fn cannot_reopen_duplicates_or_close_a_pin_active_only_strip_or_half_a_split() {
    let mut p = plan_input();
    for picks in [
        json!([1, 2]),
        json!([4, 7]),
        json!([6, 4]),
        json!([2, 2]),
        json!([2, 30]),
        json!([]),
    ] {
        p["selected"] = picks;
        assert!(plan("archive", &p.to_string()).is_none());
    }
    let mut p = reopen();
    p["returning"] = tabs(&[3, 3]);
    assert!(plan("reopen", &p.to_string()).is_none());
    p["returning"] = tabs(&[8, 9]);
    assert!(plan("reopen", &p.to_string()).is_none());
    p["returning"] = tabs(&[3, 4, 6, 7]);
    p["private"] = json!(true);
    assert!(plan("reopen", &p.to_string()).is_none());
}

#[test]
fn every_selection_round_trips_even_with_large_session_keys() {
    let first = 9_007_199_254_740_994_u64;
    let ids = (first..first + 8).collect::<Vec<_>>();
    for mask in 1..255 {
        let (closed, live): (Vec<_>, Vec<_>) = ids.iter().copied().partition(|id| mask & (1 << (id - first)) != 0);
        let source = json!({"private":false,"tabs":tabs(&ids),"selected":closed});
        let record = plan("archive", &source.to_string()).unwrap()["record"].take();
        let reply =
            run(&json!({"private":false,"original":true,"tabs":tabs(&live),"returning":tabs(&closed),"record":record}));
        let mut order = live;
        for (i, id) in closed.iter().enumerate() {
            order.insert(reply["positions"][i].as_u64().unwrap() as usize, *id);
        }
        assert_eq!(order, ids);
    }
}
