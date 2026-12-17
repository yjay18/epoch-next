/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The native switcher gets names and counts only. Selecting a Space still
//! needs a second lookup with its matching revision. A stale menu must fail
//! closed even if another Space has just taken the same name.

use super::{Catalog, MAX_SPACES, invalid};
use serde_json::{Value, json};
use std::collections::HashSet;
use std::io;

pub(super) fn menu(catalog: &Catalog, request: &Value) -> io::Result<Value> {
    if request["private"] != false {
        return Err(invalid());
    }
    let open = request["open"].as_array().ok_or_else(invalid)?;
    let live: HashSet<_> = open.iter().filter_map(Value::as_str).collect();
    let mut items: Vec<_> = catalog
        .spaces
        .iter()
        .map(|space| {
            let current = request["current"] == space.revision;
            let running = current || live.contains(space.revision.as_str());
            let mut item = space.summary();
            item["current"] = json!(current);
            item["running"] = json!(running);
            ((!current, !running), item)
        })
        .collect();
    items.sort_by_key(|(rank, _)| *rank);
    let rows = items.into_iter().map(|(_, item)| item).collect::<Vec<_>>();
    let edit = rows.first().is_some_and(|item| item["current"] == true);
    Ok(json!({"ok":true,"items":rows,"canRename":edit,"canCreate":catalog.spaces.len() < MAX_SPACES}))
}

// Reuse a matching destination. A dashboard on a different board may hold
// unsaved edits, so leave it intact and use its own tab on the next visit.
// These are the only addresses accepted by the Home and dashboard actions.
pub(crate) fn landing(request: &Value) -> Option<Value> {
    let address = request["target"].as_str()?;
    let target = address
        .strip_suffix("#focus")
        .filter(|s| s.starts_with("about:dashboard?id="))
        .unwrap_or(address);
    let private = request["private"].as_bool()?;
    let home = target == "about:newtab";
    let desired = if home {
        request["home"]
            .as_str()
            .filter(|url| crate::settings::is_home_url(url))
            .unwrap_or(target)
    } else {
        address
    };
    if !home
        && (private
            || !matches!(
                target,
                "about:dashboard"
                    | "about:dashboard#inbox"
                    | "about:dashboard?id=work"
                    | "about:dashboard?id=personal"
                    | "about:dashboard?id=studio"
            ) && !target
                .strip_prefix("about:dashboard?id=")
                .is_some_and(crate::dashboard::valid_id))
    {
        return None;
    }
    let pages = request["pages"].as_array()?;
    let index = pages
        .iter()
        .enumerate()
        .filter_map(|(i, entry)| {
            let address = entry["address"].as_str()?;
            let (base, fragment) = address.split_once('#').unwrap_or((address, ""));
            let same = if home {
                address == desired
            } else if base == "about:dashboard" || base.starts_with("about:dashboard?") {
                // An about: document can only rewrite its fragment in place.
                // The active board can differ from its original query string.
                if fragment == "inbox" || fragment.starts_with("inbox=") {
                    target == "about:dashboard#inbox"
                } else {
                    let board = fragment
                        .strip_prefix("board=")
                        .or_else(|| base.strip_prefix("about:dashboard?id="))
                        .unwrap_or("work");
                    target == "about:dashboard" || target.strip_prefix("about:dashboard?id=") == Some(board)
                }
            } else {
                false
            };
            same.then_some((entry["recent"].as_u64().unwrap_or_default(), std::cmp::Reverse(i)))
        })
        .max()
        .map(|(_, i)| i.0);
    Some(json!({"index":index,"address":desired,"focus":home,"timer":target!=address}))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::spaces::{Space, Tabs, uid};

    #[test]
    fn current_and_running_come_first_without_reading_page_contents() {
        let catalog = Catalog {
            version: 1,
            spaces: (0..5)
                .map(|i| Space {
                    id: uid(),
                    revision: uid(),
                    color: "coral".into(),
                    name: format!("Coast {i}"),
                    at: 100 - i,
                    pages: Tabs::default(),
                })
                .collect(),
        };
        let rev = |i: usize| &catalog.spaces[i].revision;
        let mut r = json!({"private":false,"current":rev(2),"open":[rev(4),rev(3),"expired"]});
        let menu_data = menu(&catalog, &r).unwrap();
        let items = menu_data["items"].as_array().unwrap();
        assert_eq!(
            items.iter().map(|s| s["name"].as_str().unwrap()).collect::<Vec<_>>(),
            ["Coast 2", "Coast 3", "Coast 4", "Coast 0", "Coast 1"]
        );
        assert!(items.iter().all(|i| i["pages"].is_null()));
        assert_eq!(menu_data["canRename"], true);
        assert_eq!(items[0]["current"], true);
        assert_eq!(items[1]["running"], true);
        assert_eq!(items[4]["running"], false);
        r["current"] = json!("retired");
        assert_eq!(menu(&catalog, &r).unwrap()["canRename"], false);
        r["private"] = json!(true);
        assert!(menu(&catalog, &r).is_err());
    }

    #[test]
    fn landing_follows_the_selected_board_and_keeps_inbox_separate() {
        let mut q = json!({"private":false,"target":"about:dashboard#inbox","pages":[
            {"address":"about:dashboard?id=work#board=personal","recent":20},
            {"address":"about:dashboard#inbox","recent":25},
            {"address":"about:dashboard?id=studio#inbox=personal","recent":30},
            {"address":"about:dashboard","recent":1},
            {"address":"https://example.test/#inbox","recent":50}
        ]});
        for (target, index) in [("#inbox", 2), ("?id=personal", 0), ("?id=work", 3), ("", 0)] {
            q["target"] = json!(format!("about:dashboard{target}"));
            assert_eq!(landing(&q).unwrap()["index"], index);
        }
        q["target"] = json!("about:dashboard#inbox");
        q["private"] = json!(true);
        assert!(landing(&q).is_none());
    }

    #[test]
    fn home_keeps_an_old_design_open_and_reuses_the_current_one() {
        let wanted = "about:newtab?design=kinetic&shape=4&motion=still";
        let mut input = json!({"private":false,"target":"about:newtab","home":wanted,"pages":[
            {"address":"about:newtab","recent":45},
            {"address":"about:newtab?design=kinetic&shape=3&motion=still","recent":36},
            {"address":wanted,"recent":1}
        ]});
        assert_eq!(landing(&input).unwrap()["index"], 2);
        input["home"] = json!("about:newtab?design=road");
        let plan = landing(&input).unwrap();
        assert!(plan["index"].is_null());
        assert_eq!(plan["address"], "about:newtab?design=road");
        for unrelated in ["https://example.test/", "about:settings", "about:newtab?x"] {
            input["home"] = json!(unrelated);
            assert_eq!(landing(&input).unwrap()["index"], 0);
        }
    }

    #[test]
    fn landing_reuses_the_most_recent_matching_tab_only() {
        let mut q = json!({"private":false,"target":"about:newtab","pages":[
            {"address":"about:newtab","recent":29},
            {"address":"about:dashboard?id=work","recent":41},
            {"address":"about:newtab","recent":36},
            {"address":"about:dashboard?id=personal","recent":50},
            {"address":"about:dashboard-fake","recent":51}
        ]});
        let index = |request: &Value| landing(request).unwrap()["index"].clone();
        assert_eq!(index(&q), 2);
        q["target"] = json!("about:dashboard?id=work");
        assert_eq!(index(&q), 1);
        q["target"] = json!("about:dashboard?id=studio");
        assert!(index(&q).is_null());
        q["target"] = json!("about:dashboard");
        assert_eq!(index(&q), 3);
        q["private"] = json!(true);
        assert!(landing(&q).is_none());
        q["target"] = json!("about:newtab");
        assert_eq!(index(&q), 2);
        q["private"] = json!(false);
        for unknown in ["about:dashboard?id=other", "https://example.test/", "about:settings"] {
            q["target"] = json!(unknown);
            assert!(landing(&q).is_none());
        }
    }
}
