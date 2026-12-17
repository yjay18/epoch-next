/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Resolve the static Home address before requesting WebContent. Every
//! already-open tab keeps its exact scene. The shuffle bag is process-local,
//! separate for private windows and independent of navigation history.

use super::{DEFAULT_HOME, HOME_OPTIONS, Settings, Store, is_valid_home};
use serde::Deserialize;
use std::time::{Duration, Instant};
use uuid::Uuid;

const GATE: Duration = Duration::from_secs(30 * 60);

pub(super) fn valid_address(url: &str) -> bool {
    if url == "about:newtab" {
        return true;
    }
    let Some(rest) = url.strip_prefix("about:newtab?design=") else {
        return false;
    };
    let choice = rest.strip_suffix("&motion=still").unwrap_or(rest);
    if let Some((id, shape)) = choice.split_once("&shape=") {
        return id == "kinetic" && matches!(shape, "1" | "2" | "3" | "4" | "5");
    }
    is_valid_home(choice)
}

pub(super) fn address(id: &str, shape: u8, still: bool) -> String {
    if id == DEFAULT_HOME && !still {
        return "about:newtab".into();
    }
    let mut url = format!("about:newtab?design={id}");
    if id == "kinetic" && shape != 1 {
        url.push_str(&format!("&shape={shape}"));
    }
    if still {
        url.push_str("&motion=still");
    }
    url
}

impl Settings {
    fn address(&self) -> String {
        address(&self.home, self.home_shape, self.home_still)
    }
}

impl Store {
    pub(crate) fn sync_home(&self, current: &str) -> Option<String> {
        if !valid_address(current) {
            return None;
        }
        let target = self.settings.address();
        (target != current).then_some(target)
    }
}

#[derive(Default)]
pub(crate) struct Session {
    regular: Bag,
    private: Bag,
}

#[derive(Default)]
struct Bag {
    remaining: Vec<&'static str>,
    last: Option<(&'static str, u8, Instant)>,
}

#[derive(PartialEq, Eq, Deserialize, Clone, Copy)]
#[serde(rename_all = "lowercase")]
enum Arrival {
    Tab,
    Window,
    Home,
}

#[derive(Deserialize)]
struct Request {
    private: bool,
    kind: Arrival,
}

impl Session {
    pub(crate) fn arrive(&mut self, store: &Store, data: &str) -> Option<String> {
        if data.len() > 160 {
            return None;
        }
        let request: Request = serde_json::from_str(data).ok()?;
        let bag = if request.private {
            &mut self.private
        } else {
            &mut self.regular
        };
        let url = bag.pick(&store.settings, request.kind, Instant::now());
        serde_json::to_string(&url).ok()
    }
}

impl Bag {
    fn pick(&mut self, settings: &Settings, kind: Arrival, now: Instant) -> String {
        if settings.home != "shuffle" {
            return settings.address();
        }
        if let Some((design, shape, last)) = self.last
            && kind != Arrival::Tab
            && now.saturating_duration_since(last) < GATE
        {
            return address(design, shape, settings.home_still);
        }
        let seed = Uuid::new_v4().as_u128();
        if self.remaining.is_empty() {
            self.remaining.extend(
                HOME_OPTIONS
                    .iter()
                    .map(|(id, _)| *id)
                    .filter(|id| !matches!(*id, "shuffle" | "road")),
            );
            // On refill the previous design remains in the bag, but it
            // cannot be the first entry out of the next cycle.
            if let Some((previous, ..)) = self.last
                && let Some(i) = self.remaining.iter().position(|&id| id == previous)
            {
                let last = self.remaining.len() - 1;
                self.remaining.swap(i, last);
            }
        }
        let last = self.remaining.last().copied();
        let defer_last = self.last.is_some_and(|(previous, ..)| Some(previous) == last);
        let count = self.remaining.len().saturating_sub(usize::from(defer_last));
        if count == 0 {
            return address(DEFAULT_HOME, 1, settings.home_still);
        }
        let design = self.remaining.swap_remove((seed as usize) % count);
        let shape = if design == "kinetic" {
            ((seed >> 96) % 5 + 1) as u8
        } else {
            1
        };
        self.last = Some((design, shape, now));
        address(design, shape, settings.home_still)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::collections::HashSet;

    fn shuffle() -> Settings {
        Settings {
            home: "shuffle".into(),
            ..Settings::default()
        }
    }

    #[test]
    fn new_tabs_see_each_dotted_scene_once_per_cycle_with_no_boundary_repeat() {
        let start = Instant::now();
        let mut bag = Bag::default();
        let settings = shuffle();
        let mut previous = "";
        for _ in 0..50 {
            let mut used = HashSet::new();
            for _ in 0..17 {
                let address = bag.pick(&settings, Arrival::Tab, start);
                assert!(valid_address(&address));
                let (design, shape, _) = bag.last.unwrap();
                assert_ne!(design, previous);
                previous = design;
                assert!((1..=5).contains(&shape));
                assert!(used.insert(design));
                assert!(!matches!(design, "shuffle" | "road"));
            }
            assert!(bag.remaining.is_empty());
            assert!(used.contains(DEFAULT_HOME) && used.contains("kinetic"));
        }
    }

    #[test]
    fn home_and_window_keep_the_current_scene_for_thirty_minutes_without_a_timer() {
        let start = Instant::now();
        let mut bag = Bag::default();
        let settings = shuffle();
        let first = bag.pick(&settings, Arrival::Window, start);
        assert_eq!(
            bag.pick(&settings, Arrival::Home, start + GATE - Duration::from_millis(1)),
            first
        );
        let second = bag.pick(&settings, Arrival::Home, start + GATE);
        assert_ne!(second, first);
        assert_eq!(bag.pick(&settings, Arrival::Window, start + GATE), second);
        let newer = bag.pick(&settings, Arrival::Tab, start + GATE);
        assert_ne!(newer, second);
        assert_eq!(bag.pick(&settings, Arrival::Home, start + GATE), newer);
        let pinned = Settings {
            home: "kinetic".into(),
            home_shape: 4,
            home_still: true,
            ..Settings::default()
        };
        assert_eq!(
            bag.pick(&pinned, Arrival::Tab, start + GATE),
            "about:newtab?design=kinetic&shape=4&motion=still"
        );
        assert_eq!(bag.remaining.len(), 14);
    }

    #[test]
    fn only_native_arrivals_advance_the_matching_bag() {
        let mut store = Store::default();
        store.apply_json(r#"{"home":"shuffle","home_still":true}"#).unwrap();
        let mut session = Session::default();
        assert_eq!(
            store.sync_home("about:newtab").unwrap(),
            "about:newtab?design=shuffle&motion=still"
        );
        for bad in ["{}", r#"{"kind":"tab"}"#, r#"{"kind":"wake","private":false}"#] {
            assert!(session.arrive(&store, bad).is_none());
        }
        let raw = session.arrive(&store, r#"{"private":true,"kind":"tab"}"#).unwrap();
        let url: String = serde_json::from_str(&raw).unwrap();
        assert!(url.ends_with("&motion=still") && valid_address(&url));
        assert!(session.regular.last.is_none());
        let mark = session.private.last;
        session.arrive(&store, r#"{"private":false,"kind":"tab"}"#).unwrap();
        assert_eq!(session.private.last, mark);
    }

    #[test]
    fn unknown_urls_and_corrupt_settings_cannot_become_home() {
        for url in [
            "about:newtab?design=lunar&shape=4",
            "about:newtab?design=kinetic&shape=9",
            "about:newtab?design=kinetic&shape=02",
            "about:newtab?design=nebula&motion=on",
            "about:newtab?design=road&motion=still&motion=still",
            "about:newtab?design=shuffle&shape=2",
            "about:newtab?design=tide#saved",
            "https://example.test/?design=shuffle",
        ] {
            assert!(!valid_address(url));
            assert!(Store::default().sync_home(url).is_none());
        }
        let mut store = Store::default();
        for bad in [
            r#"{"home":"kinetic","home_shape":6}"#,
            r#"{"home_still":1}"#,
            r#"{"home_shape":"3"}"#,
        ] {
            assert!(store.apply_json(bad).is_err());
            assert_eq!(store.home(), DEFAULT_HOME);
        }
    }
}
