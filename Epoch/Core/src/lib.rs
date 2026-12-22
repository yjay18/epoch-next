/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Epoch Next's own logic. The browser's C++ hands it what Epoch Next's pages send, and shows them what it answers.

#[path = "../../../Libraries/RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../Libraries/RustPanic.rs"]
mod rust_panic;

mod ai_marked;
mod audio;
pub mod bar;
mod captions;
mod chat;
mod companion;
mod compare;
mod dashboard;
mod drawings;
mod ghost;
mod groups;
mod highlights;
mod import;
mod inspect;
mod lab;
mod layout;
mod looks;
mod no_ai_search;
mod notes;
mod notes_image;
mod outline;
mod page_context;
mod paper;
mod passwords;
mod pdf;
mod peek;
mod performance;
pub mod platform;
mod player;
mod present;
mod profiles;
mod provider;
mod reading;
mod recall;
mod recent;
mod research;
mod restyle;
mod sealed;
pub mod settings;
mod sleep;
mod snooze;
mod spaces;
mod split;
pub mod storage;
mod tour;
mod trail;
mod usage;
mod video;
mod visualizer;
mod voice;

use std::collections::{HashMap, HashSet};
use std::ffi::c_void;
use std::path::Path;
use std::sync::{Arc, Mutex, OnceLock};

#[derive(Default)]
struct State {
    store: settings::Store,
    home: settings::home::Session,
    notes: Option<storage::Store>,
    reading: Arc<Mutex<reading::Library>>,
    chat: chat::Chat,
    comparisons: compare::Sessions,
    research: research::Sessions,
    ghosts: ghost::Tasks,
    visualizers: visualizer::Visualizers,
    dashboards: Arc<Mutex<dashboard::Dashboards>>,
    spaces: Arc<Mutex<spaces::Spaces>>,
    trails: trail::Trails,
    marks: outline::Marks,
    highlights: Arc<Mutex<highlights::Highlights>>,
    tools: bar::tools::Tools,
    looks: looks::Looks,
    recall: recall::Service,
    lab: lab::Service,
    presentations: present::Sessions,
    profiles: profiles::Profiles,
    restyle: restyle::RestyleStore,
    performance: performance::Monitor,
    videos: video::Menus,
    captions: captions::Captions,
    companion: companion::Session,
    passwords: passwords::Vault,
    note_locks: HashMap<String, HashSet<u64>>,
    web_page_loaded: bool,
    platform: platform::Platform,
}


static STATE: OnceLock<Mutex<State>> = OnceLock::new();
static EVENT_SINK: OnceLock<Mutex<Option<EventSink>>> = OnceLock::new();

fn with_state<R>(f: impl FnOnce(&mut State) -> R) -> R {
    let mutex = STATE.get_or_init(|| Mutex::new(State::default()));
    let mut guard = mutex.lock().unwrap_or_else(|poison| poison.into_inner());
    f(&mut guard)
}

fn event_sink_slot() -> &'static Mutex<Option<EventSink>> {
    EVENT_SINK.get_or_init(|| Mutex::new(None))
}

/// Pushes an event with JSON payload to every open Epoch Next page via the registered C++ event sink.
/// Callers must not hold `STATE`'s mutex while calling this.
pub fn emit_event(event: &str, data: &serde_json::Value) {
    let sink = *event_sink_slot().lock().unwrap_or_else(|poison| poison.into_inner());
    let Some(sink) = sink else {
        return;
    };
    let Ok(payload) = serde_json::to_string(data) else {
        return;
    };
    // SAFETY: `sink` was registered by C++ and copies `event` and `payload` before returning.
    unsafe { sink(event.as_ptr(), event.len(), payload.as_ptr(), payload.len()) };
}

fn is_web_page_url(url: &str) -> bool {
    url.starts_with("http://") || url.starts_with("https://")
}

/// Initializes Epoch Next's settings store from the profile's data directory and resets session launch state.
pub fn init(data_dir: &Path) {
    with_state(|state| {
        let platform = state.platform;
        // Reset the whole profile together. A newly added session cache must
        // not survive reinitialization just because it has no settings file.
        *state = State {
            store: settings::Store::open(data_dir),
            notes: Some(storage::Store::new(data_dir)),
            platform,
            ..Default::default()
        };
    });
}

pub fn quiet_launch() -> bool {
    with_state(|state| state.store.quiet_launch())
}

pub fn set_quiet_launch(enabled: bool) -> bool {
    with_state(|state| state.store.set_quiet_launch(enabled).is_ok())
}

/// Whether automatic background jobs should wait until the first http/https page has loaded.
pub fn should_defer_background_job() -> bool {
    with_state(|state| state.store.quiet_launch() && !state.web_page_loaded)
}

/// Notes that a top-level page finished loading. Returns true once, when the first http or https
/// page finishes loading while quiet launch was holding automatic background jobs.
pub fn note_page_loaded(url: &str) -> bool {
    if !is_web_page_url(url) {
        return false;
    }
    with_state(|state| {
        if state.web_page_loaded {
            return false;
        }
        state.web_page_loaded = true;
        state.store.quiet_launch()
    })
}

/// Resolves address-bar input against Epoch Next's slash commands, site keywords, and bangs.
pub fn resolve_bar_input(input: &str) -> Option<bar::BarResolution> {
    with_state(|state| bar::resolve_for(state.platform, input, state.store.site_keywords(), state.store.bangs()))
}

/// Whether `url` is one of Epoch Next's own new-tab addresses (`about:newtab` or `about:newtab?design=<id>`).
pub fn is_home_url(url: &str) -> bool {
    settings::is_home_url(url)
}

/// Returns the updated new-tab URL when `current_url` is one of Epoch Next's own home addresses and differs
/// from the currently configured Home setting. Returns `None` for custom user new-tab URLs.
pub fn synced_new_tab_url(current_url: &str) -> Option<String> {
    with_state(|state| state.store.sync_home(current_url))
}

/// Rewrites a search URL to its AI-free page while Chat is switched off on disk.
pub fn no_ai_search_url(url: &str) -> Option<String> {
    // Only search addresses read the switch, so other page loads never touch the disk.
    let rewritten = no_ai_search::no_ai_search_url(url)?;
    let store = with_state(|state| state.notes.clone());
    if store.as_ref().is_some_and(chat::enabled_on_disk) {
        return None;
    }
    Some(rewritten)
}

/// Decodes Google, Bing, and DuckDuckGo redirect wrappers for "Mark site as AI".
pub fn ai_marked_unwrap_url(url: &str) -> String {
    ai_marked::unwrap_url(url)
}

/// Computes per-document AI-marked hiding policy JSON, or `None` when disabled/ineligible.
pub fn ai_marked_policy_json(
    frame_url: &str,
    top_url: &str,
    enabled: bool,
    user_sites: &[String],
) -> Option<String> {
    ai_marked::policy_json_for_document(frame_url, top_url, enabled, user_sites)
}

pub fn ai_marked_search_engine(url: &str) -> Option<&'static str> {
    ai_marked::search_engine_of(url)
}

/// What Epoch Next's core answers the message `name` (with JSON `data`) from one of Epoch Next's pages with, as JSON.
pub fn answer(name: &str, data: &str) -> Option<String> {
    if name == "home:arrive" {
        return with_state(|state| state.home.arrive(&state.store, data));
    }
    if let Some(method) = name.strip_prefix("lab:") {
        let reply = with_state(|s| s.lab.call(s.notes.as_ref(), s.dashboards.clone(), method, data));
        if reply.changed {
            emit_event("lab:changed", &serde_json::json!({}));
            if let Some(board) = reply.board {
                emit_event("dashboard:changed", &serde_json::json!({"id":board,"insights":true}));
            }
        }
        return Some(reply.raw);
    }
    if let Some(method) = name.strip_prefix("profiles:") {
        return Some(with_state(|s| s.profiles.answer(s.notes.as_ref(), method, data)).to_string());
    }
    if name == "peek:describe" {
        return peek::describe(data).map(|p| p.to_string());
    }
    if let Some(method) = name.strip_prefix("performance:") {
        return with_state(|s| Some(s.performance.answer(s.notes.as_ref()?, method, data)));
    }
    if name == "tour:practice" {
        return Some(tour::answer(data).to_string());
    }
    if name == "bar:guide" {
        return with_state(|s| bar::tools::guide::answer_for(s.platform, data));
    }
    if let Some(method) = name.strip_prefix("looks:") {
        let value = with_state(|s| Some(s.looks.answer(s.notes.as_ref()?, method, data)))?;
        if matches!(method, "apply" | "install" | "remove" | "reset" | "undo") && value["ok"] == true {
            emit_event("looks:changed", &serde_json::json!({ "revision":value["revision"] }));
        }
        return Some(value.to_string());
    }
    if name == "recall:draft" {
        let value: String = serde_json::from_str(data).ok()?;
        let text = bar::recall_input(&value).unwrap_or_default();
        return serde_json::to_string(&text.chars().take(200).collect::<String>()).ok();
    }
    if let Some(method) = name.strip_prefix("recall:") {
        return with_state(|s| Some(s.recall.handle(s.notes.as_ref()?, method, data)));
    }
    if name == "research:address" {
        return research::check_address(data);
    }
    if name == "ghost:shutdown" {
        with_state(|s| s.ghosts = ghost::Tasks::default());
        return Some("true".into());
    }
    if let Some(method) = name.strip_prefix("ghost:") {
        let value = with_state(|s| s.ghosts.answer(s.notes.as_ref(), &mut s.chat, method, data));
        if method == "note" && value["ok"] == true {
            emit_event("docs:changed", &serde_json::json!({"id":value["id"]}));
        }
        return Some(value.to_string());
    }
    if let Some(method) = name.strip_prefix("research:") {
        use serde_json::json;
        let payload = (data.len() <= 4 * 1024 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let reply = with_state(|s| match (&s.notes, payload) {
            (Some(store), Some(payload)) => s.research.call(store, &mut s.chat, method, &payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Research unavailable"}),
        });
        if method == "note" && reply["ok"] == true {
            emit_event("docs:changed", &json!({"id":reply["id"]}));
        }
        if reply["ok"] == true && (matches!(method, "saveRoutine" | "editRoutine" | "deleteRoutine" | "skipRoutine")
            || (method == "step" && reply["report"]["changed"].is_array()))
        {
            emit_event("research:reminders", &json!({}));
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("visualizer:") {
        use serde_json::json;
        let payload = (data.len() <= 512 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let reply = with_state(|s| match (&s.notes, payload) {
            (Some(store), Some(payload)) => s.visualizers.call(store, method, &payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Visualizer unavailable"}),
        });
        if method == "look" && reply["ok"] == true {
            emit_event("visualizer:changed", &reply["look"]);
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("compare:") {
        use serde_json::json;
        let payload = (data.len() <= 3 * 1024 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let reply = with_state(|s| match (&s.notes, payload) {
            (Some(store), Some(payload)) => s.comparisons.call(store, &mut s.chat, method, &payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Comparison unavailable"}),
        });
        if method == "note" && reply["ok"] == true {
            emit_event("docs:changed", &json!({"id":reply["id"]}));
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("dashboard:") {
        use serde_json::{Value, json};
        let (store, boards, library, spaces) = with_state(|s| (s.notes.clone(), s.dashboards.clone(), s.reading.clone(), s.spaces.clone()));
        let limit = if method == "browserRows" { 1024 * 1024 } else { 64 * 1024 };
        let payload = (data.len() <= limit).then(|| serde_json::from_str::<Value>(data).ok()).flatten();
        let reply = match (store, payload) {
            (Some(store), Some(payload)) => match method {
                "notes" => dashboard::recent_notes(&store),
                "browserUsage" => with_state(|s| s.chat.dashboard_usage(&store)),
                "reading" => library.lock().unwrap_or_else(|e| e.into_inner()).recent(&store),
                "spaces" => spaces.lock().unwrap_or_else(|e| e.into_inner()).call(&store,"list",&Value::Null),
                _ => boards.lock().unwrap_or_else(|e| e.into_inner()).call(&store, method, &payload),
            }.unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Dashboard is unavailable"}),
        };
        if reply["ok"] == true {
            if matches!(method, "focusConfigure" | "focusStart" | "focusEnd" | "focusAllow" | "timer" | "remove") {
                emit_event("dashboard:focusChanged", &json!({}));
            }
            match method {
                "note" | "inboxNote" => emit_event("docs:changed", &json!({"id":reply["id"]})),
                "get" | "notes" | "spaces" | "reading" | "inbox" | "inboxRead" | "route" | "takeDraft" => {},
                "clockRead" | "clockZones" | "activity" => {},
                "focusRead" | "focusState" | "focusMatch" => {},
                "browserAllowed" | "browserRows" | "browserUsage" => {},
                "watchStart" | "watchPreview" | "watchDue" | "watchFetch" | "watchTarget" => {},
                "watchFinish" | "watchSettings" | "watchPause" | "watchAck" => {
                    emit_event("dashboard:changed", &json!({"id":reply["board"]["id"],"watch":true}));
                }
                "capturePage" | "inboxAdd" | "inboxUndo" | "inboxDelete" => {
                    if reply["duplicate"] != true {
                        emit_event("dashboard:inbox", &json!({}));
                    }
                },
                _ => emit_event("dashboard:changed", &json!({"id":reply["board"]["id"],"revision":reply["board"]["revision"]})),
            }
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("split:") {
        return split::handle(method, data);
    }
    if let Some(method) = name.strip_prefix("layout:") {
        return layout::handle(method, data);
    }
    if let Some(method) = name.strip_prefix("outline:") {
        // Only native menu requests can exchange these page-local actions.
        return with_state(|s| s.marks.handle(method, data));
    }
    if let Some(method) = name.strip_prefix("highlights:") {
        let (store, highlights) = with_state(|s| (s.notes.clone(), s.highlights.clone()));
        return Some(highlights.lock().unwrap_or_else(|e| e.into_inner()).handle(store.as_ref()?, method, data));
    }
    if let Some(method) = name.strip_prefix("trail:") {
        return Some(with_state(|s| s.trails.handle(method, data)));
    }
    if let Some(method) = name.strip_prefix("groups:") {
        return Some(groups::handle(method, data));
    }
    if let Some(method) = name.strip_prefix("recent:") {
        return recent::handle(method, data);
    }
    if let Some(method) = name.strip_prefix("snooze:") {
        return with_state(|s| Some(snooze::answer(s.notes.as_ref()?, method, data).to_string()));
    }
    if let Some(method) = name.strip_prefix("sleep:") {
        return Some(sleep::handle(method, data));
    }
    if let Some(action) = name.strip_prefix("bar:lookup:") {
        return bar::lookup::handle(action, data);
    }
    if let Some(action) = name.strip_prefix("player:") {
        return player::handle(action, data);
    }
    if let Some(action) = name.strip_prefix("inspect:") {
        return inspect::handle(action, data);
    }
    if let Some(action) = name.strip_prefix("paper:") {
        let (store, library) = with_state(|s| (s.notes.clone(), s.reading.clone()));
        let result = paper::prepare(store.as_ref(), &library, action, data)
            .unwrap_or_else(|e| serde_json::json!({"ok":false,"message":e.to_string()}));
        return Some(result.to_string());
    }
    if let Some(action) = name.strip_prefix("video:") {
        return with_state(|s| s.videos.handle(action, data));
    }
    if let Some(action) = name.strip_prefix("captions:") {
        return with_state(|s| Some(s.captions.handle(s.notes.as_ref()?, action, data)));
    }
    if let Some(action) = name.strip_prefix("present:") {
        return with_state(|s| s.presentations.handle(action, data));
    }
    if let Some(action) = name.strip_prefix("bar:tools:") {
        return with_state(|s| {
            let store = s.notes.as_ref()?;
            let chat = s.chat.enabled(store);
            Some(s.tools.answer_for(s.platform, store, chat, action, data).to_string())
        });
    }
    if name == "bar:commands" {
        let query = serde_json::from_str::<serde_json::Value>(data).ok()?;
        let input = query["input"].as_str()?;
        let private = query["private"].as_bool()?;
        let limit = query["limit"].as_u64()?.min(64) as usize;
        let (platform, chat) = with_state(|s| {
            (
                s.platform,
                !private && s.notes.as_ref().is_some_and(|store| s.chat.enabled(store)),
            )
        });
        let mut rows = bar::suggestions_for(platform, input, private, chat, limit);
        if dashboard::Dashboards::command_prefix(input) {
            if private {
                // Don't read regular-window names or ask other suggestion providers.
                rows.get_or_insert_with(|| serde_json::Value::Array(Vec::new()));
            } else if let Some((store, boards)) = with_state(|s| Some((s.notes.clone()?, s.dashboards.clone()))) {
                boards.lock().unwrap_or_else(|e| e.into_inner()).suggest(&store,input,limit,&mut rows);
            }
        }
        return rows.map(|items| items.to_string());
    }
    if let Some(method) = name.strip_prefix("voice:") {
        let payload = (data.len() <= 64 * 1024)
            .then(|| serde_json::from_str::<serde_json::Value>(data).ok())
            .flatten()
            .unwrap_or(serde_json::Value::Null);
        return Some(voice::call(method, &payload).to_string());
    }
    if name == "chat:route" {
        return provider::route(data);
    }
    if let Some(method) = name.strip_prefix("restyle:") {
        use serde_json::{Value, json};
        let payload = (data.len() <= 64 * 1024)
            .then(|| serde_json::from_str::<Value>(data).ok())
            .flatten();
        let mut reply = with_state(|s| match payload {
            Some(payload) if method == "urlAllowed" => {
                let dummy = storage::Store::new(std::path::PathBuf::new());
                s.restyle
                    .call(&dummy, method, &payload)
                    .unwrap_or_else(|error| json!({"ok": false, "message": error.to_string()}))
            }
            Some(payload) => match &s.notes {
                Some(store) => s
                    .restyle
                    .call(store, method, &payload)
                    .unwrap_or_else(|error| json!({"ok": false, "message": error.to_string()})),
                None => json!({"ok": false, "message": "Restyle is unavailable"}),
            },
            None => json!({"ok": false, "message": "Invalid restyle request"}),
        });
        let changed = reply
            .as_object_mut()
            .and_then(|o| o.remove("_changed"))
            .and_then(|v| v.as_str().map(str::to_owned));
        if reply["ok"] == true
            && let Some(origin) = changed
        {
            emit_event("restyle:changed", &json!({"origin": origin}));
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("chat:") {
        use serde_json::json;
        let payload = (data.len() <= 3 * 1024 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let mut reply = with_state(|s| match (&s.notes, payload) {
            (Some(store), Some(payload)) => s
                .chat
                .call_with_platform(s.platform, store, method, &payload, &s.note_locks, &mut s.restyle)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Chat is unavailable"}),
        });
        let docs_changed = reply
            .as_object_mut()
            .and_then(|o| o.remove("_docsChanged"))
            .is_some_and(|v| v == true);
        let draw_changed: Vec<String> = reply
            .as_object_mut()
            .and_then(|o| o.remove("_drawChanged"))
            .and_then(|v| v.as_array().map(|a| a.iter().filter_map(|x| x.as_str().map(str::to_owned)).collect()))
            .unwrap_or_default();
        let docs_changed_drawings: Vec<String> = reply
            .as_object_mut()
            .and_then(|o| o.remove("_docsChangedDrawings"))
            .and_then(|v| v.as_array().map(|a| a.iter().filter_map(|x| x.as_str().map(str::to_owned)).collect()))
            .unwrap_or_default();
        let chat_changed_board = reply
            .as_object_mut()
            .and_then(|o| o.remove("_chatChangedBoard"))
            .and_then(|v| v.as_str().map(str::to_owned));
        let restyle_changed = reply
            .as_object_mut()
            .and_then(|o| o.remove("_restyleChanged"))
            .and_then(|v| v.as_str().map(str::to_owned));
        if reply["ok"] == true {
            if docs_changed {
                emit_event("docs:changed", &json!({}));
            }
            for id in &draw_changed {
                emit_event("draw:changed", &json!({"id": id}));
                if matches!(method, "finish" | "cardAnswer" | "toolDone") {
                    emit_event("docs:changed", &json!({"drawing": id}));
                }
            }
            for id in &docs_changed_drawings {
                emit_event("docs:changed", &json!({"drawing": id}));
            }
            if let Some(origin) = restyle_changed {
                emit_event("restyle:changed", &json!({"origin": origin}));
            }
            match method {
                "note" => emit_event("docs:changed", &json!({"id":reply["id"]})),
                "enable" => emit_event("chat:enabled", &json!({"enabled":reply["enabled"]})),
                "begin" => {
                    if reply["continue"] == "done" {
                        emit_event("chat:changed", &json!({}));
                    } else {
                        emit_event("chat:usage", &json!({}));
                    }
                }
                "beginImage" | "stop" => emit_event("chat:usage", &json!({})),
                "configure" | "keyChanged" => emit_event("chat:settings", &json!({})),
                "remove" | "keepNote" | "undoNote" | "keepRestyle" | "undoRestyle" => emit_event("chat:changed", &json!({})),
                "keepBoard" | "undoBoard" => {
                    if let Some(board_id) = chat_changed_board {
                        emit_event("chat:changed", &json!({"board": board_id}));
                    }
                }
                "finish" | "cardAnswer" | "toolDone" => {
                    if reply.get("thread").is_some() {
                        emit_event("chat:changed", &json!({}));
                    } else if reply["continue"] == "request" {
                        emit_event("chat:usage", &json!({}));
                    }
                }
                "agentPause" => {
                    if reply["paused"] == true {
                        emit_event("chat:agentPaused", &reply["card"]);
                    }
                }
                _ => {}
            }
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("spaces:") {
        use serde_json::json;
        let (store, spaces) = with_state(|s| (s.notes.clone(), s.spaces.clone()));
        let payload = (data.len() <= 4 * 1024 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let reply = match (store, payload) {
            (Some(store), Some(payload)) => spaces.lock().unwrap_or_else(|e| e.into_inner())
                .call(&store, method, &payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Spaces are unavailable"}),
        };
        if reply["ok"] == true {
            match method {
                "note" | "collect" => emit_event("docs:changed", &json!({"id":reply["id"]})),
                "save" | "remove" => emit_event("spaces:changed", &json!({})),
                _ => {}
            }
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("reading:") {
        use serde_json::json;
        let (store, library) = with_state(|s| (s.notes.clone(), s.reading.clone()));
        let payload = (data.len() <= 3 * 1024 * 1024).then(|| serde_json::from_str(data).ok()).flatten();
        let reply = match (store, payload) {
            (Some(store), Some(payload)) => library.lock().unwrap_or_else(|e| e.into_inner())
                .call(&store, method, &payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            _ => json!({"ok":false,"message":"Reading list is unavailable"}),
        };
        if reply["ok"] == true {
            match method {
                "note" => emit_event("docs:changed", &json!({"id":reply["id"]})),
                "remove" => emit_event("reading:changed", &json!({"removed":reply["removed"]})),
                "audio" if reply["marked"].is_string() =>
                    emit_event("reading:changed", &json!({"read":reply["marked"]})),
                "capture" | "clip" | "save" | "read" | "mark" | "unmark" =>
                    emit_event("reading:changed", &json!({})),
                _ => {}
            }
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("import:") {
        let payload = serde_json::from_str(data).unwrap_or_default();
        let reply = import::call(method, &payload);
        if reply["state"] == "done" && reply["result"]["spaces"].as_u64().unwrap_or(0) > 0 {
            emit_event("spaces:changed", &serde_json::json!({}));
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("draw:") {
        use serde_json::{Value, json};
        let limit = if method == "export" {
            drawings::EXPORT_PNG_BYTES / 3 * 4 + 8192
        } else {
            22 * 1024 * 1024
        };
        let payload = (data.len() <= limit)
            .then(|| serde_json::from_str::<Value>(data).ok()).flatten();
        let reply = with_state(|state| match (&state.notes, &payload) {
            (Some(store), Some(payload)) if method == "ai-action" => state
                .chat
                .draw_action(store, payload)
                .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()})),
            (Some(store), Some(payload)) => {
                let mut reply = drawings::call(store, method, payload)
                    .unwrap_or_else(|error| json!({"ok":false,"message":error.to_string()}));
                if method == "get" && reply["ok"] == true {
                    reply["chatEnabled"] = json!(state.chat.enabled(store));
                }
                if method == "draft"
                    && reply["ok"] == true
                    && reply["resolved"] == true
                    && let Some(id_str) = payload["id"].as_str()
                {
                    let status = if payload["what"] == "undo" { "undone" } else { "kept" };
                    state.chat.mark_board_draft_resolved(store, id_str, status, None);
                }
                reply
            }
            _ => json!({"ok":false,"message":"Drawing storage is unavailable"}),
        });
        if method == "save" && reply["ok"] == true {
            let id = &payload.as_ref().unwrap()["id"];
            emit_event("draw:changed", &json!({"id":id}));
            emit_event("docs:changed", &json!({"drawing":id}));
        }
        if method == "draft" && reply["ok"] == true && reply["resolved"] == true {
            let payload = payload.as_ref().unwrap();
            let id = &payload["id"];
            emit_event("draw:changed", &json!({"id": id}));
            if payload["what"] == "undo" {
                emit_event("docs:changed", &json!({"drawing": id}));
            }
            emit_event("chat:changed", &json!({"board": id}));
        }
        return Some(reply.to_string());
    }
    if let Some(method) = name.strip_prefix("docs:") {
        use serde_json::{Value, json};
        // JSON can encode one Markdown byte as a six-byte escape.
        let limit = if method == "image-add" {
            14 * 1024 * 1024
        } else {
            6 * 1024 * 1024 + 8192
        };
        let payload = (data.len() <= limit)
            .then(|| serde_json::from_str::<Value>(data).ok())
            .flatten();
        let Some(payload) = payload else {
            return Some(json!({"ok":false,"message":"Invalid Notes request"}).to_string());
        };
        if method == "lock" {
            let reply = with_state(|state| {
                let Some(owner) = payload["_owner"].as_u64().filter(|n| *n > 0) else {
                    return json!({"ok": false, "message": "Invalid edit lock"});
                };
                let Some(id) = payload["id"].as_str().filter(|id| notes::valid_id(id)) else {
                    return json!({"ok": false, "message": "Invalid edit lock"});
                };
                let Some(locked) = payload["locked"].as_bool() else {
                    return json!({"ok": false, "message": "Invalid edit lock"});
                };
                if locked {
                    state.note_locks.entry(id.to_owned()).or_default().insert(owner);
                } else if let Some(owners) = state.note_locks.get_mut(id) {
                    owners.remove(&owner);
                    if owners.is_empty() {
                        state.note_locks.remove(id);
                    }
                }
                json!({"ok": true})
            });
            return Some(reply.to_string());
        }
        if method == "unlockOwner" {
            let reply = with_state(|state| {
                if let Some(owner) = payload["_owner"].as_u64().filter(|n| *n > 0) {
                    state.note_locks.retain(|_, owners| {
                        owners.remove(&owner);
                        !owners.is_empty()
                    });
                }
                json!({"ok": true})
            });
            return Some(reply.to_string());
        }
        let reply = with_state(|state| match &state.notes {
            Some(store) => notes::call(store, method, &payload)
                .unwrap_or_else(|error| json!({"ok": false, "message": error.to_string()})),
            None => json!({"ok": false, "message": "Notes storage is unavailable"}),
        });
        if reply["ok"] == true
            && matches!(
                method,
                "create"
                    | "update"
                    | "restore"
                    | "move"
                    | "order"
                    | "delete"
                    | "pin"
                    | "trash-restore"
                    | "hard-delete"
                    | "empty-trash"
                    | "template-save"
                    | "template-create"
                    | "template-rename"
                    | "template-delete"
                    | "preferences"
                    | "folder-create"
                    | "folder-update"
                    | "folder-delete"
                    | "reorder"
            )
        {
            let id = if reply["refreshAll"] == true {
                &Value::Null
            } else {
                reply["doc"].get("id").unwrap_or(&payload["id"])
            };
            emit_event("docs:changed", &json!({"id": id}));
        }
        return Some(reply.to_string());
    }
    match name {
        "hello" => serde_json::to_string(&format!("Epoch Next core {} is running", env!("CARGO_PKG_VERSION"))).ok(),
        "loadEpochSettings" => Some(with_state(|state| state.store.snapshot_json())),
        "setEpochSettings" => {
            let (reply, changed_snapshot) = with_state(|state| match state.store.apply_json(data) {
                Ok(changed) => {
                    let snapshot = state.store.snapshot_value();
                    (snapshot.to_string(), changed.then_some(snapshot))
                }
                Err(message) => (state.store.snapshot_json_with_error(Some(&message)), None),
            });
            if let Some(snapshot) = changed_snapshot {
                emit_event("epoch:settings-changed", &snapshot);
            }
            Some(reply)
        }
        _ => None,
    }
}

/// # Safety
/// The UI borrows a 32-byte account and a separate 32-byte key from
/// Keychain. Only the matching native chat editor can use this key.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_memory_unlock(
    slot: *const u8, slot_len: usize, key: *const u8, key_len: usize, create: bool, owner: u64,
) -> bool {
    if slot.is_null() || slot_len != 32 || key.is_null() || key_len != 32 || owner == 0 {
        return false;
    }
    let slot = unsafe { ak::slice_from_raw_parts(slot, slot_len) };
    let Ok(name) = std::str::from_utf8(slot) else { return false };
    let mut secret = zeroize::Zeroizing::new([0u8;32]);
    secret.copy_from_slice(unsafe { ak::slice_from_raw_parts(key, key_len) });
    with_state(|state| match (state.platform.chat_memories(), &state.notes) {
        (true, Some(store)) => state.chat.unlock_memory(store, name, secret, create, owner).is_ok(),
        _ => false,
    })
}

/// # Safety
/// The UI borrows 32 key bytes from the platform credential store, and a
/// separate 32-byte ASCII account identifier. Neither pointer escapes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_recall_unlock(
    slot: *const u8, slot_len: usize, key: *const u8, key_len: usize, create: bool, owner: u64,
) -> u64 {
    if slot.is_null() || slot_len != 32 || key.is_null() || key_len != 32 || owner == 0 {
        return 0;
    }
    let slot = unsafe { ak::slice_from_raw_parts(slot, slot_len) };
    let Ok(name) = std::str::from_utf8(slot) else { return 0 };
    let mut secret = zeroize::Zeroizing::new([0u8;32]);
    secret.copy_from_slice(unsafe { ak::slice_from_raw_parts(key, key_len) });
    with_state(|state| match &state.notes {
        Some(store) => state.recall.unlock(store, name.to_owned(), secret, create, owner),
        None => 0,
    })
}

fn reply_json(context: *mut c_void, reply: Reply, value: &serde_json::Value) {
    let text = value.to_string();
    // SAFETY: The caller's `reply` copies the text before returning.
    unsafe { reply(context, text.as_ptr(), text.len()) };
}

fn borrowed_str<'a>(text: *const u8, length: usize) -> Option<&'a str> {
    if text.is_null() || length > 4096 {
        return None;
    }
    // SAFETY: The callers below borrow `length` bytes for the call.
    std::str::from_utf8(unsafe { ak::slice_from_raw_parts(text, length) }).ok()
}

fn link_reply(result: Result<serde_json::Value, &'static str>) -> serde_json::Value {
    result.unwrap_or_else(|message| serde_json::json!({"ok":false,"message":message}))
}

/// Epoch Browser logins: status and switch, for the native settings handler only.
///
/// # Safety
/// `profile` borrows `profile_len` bytes or is null. `reply` copies the answer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_link_status(temporary: bool, context: *mut c_void, reply: Reply) {
    reply_json(context, reply, &with_state(|s| s.companion.status_for(s.platform, &s.store, temporary)));
}

/// # Safety
/// See `epoch_core_link_status`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_link_set(
    on: bool, profile: *const u8, profile_len: usize, temporary: bool, context: *mut c_void, reply: Reply,
) {
    let profile = borrowed_str(profile, profile_len);
    let value = with_state(|s| {
        s.companion
            .set_for(s.platform, &mut s.store, on, profile, temporary)
            .map(|()| s.companion.status_for(s.platform, &s.store, temporary))
    });
    reply_json(context, reply, &link_reply(value));
}

/// Unlocks with the platform credential's bytes. In fixture mode Rust ignores
/// `secret` and reads only `EPOCH_LINK_SECRET`. `off_on_failure` returns the switch to off.
///
/// # Safety
/// `secret` borrows `secret_len` bytes or is null. Rust copies it into memory it wipes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_link_unlock(
    secret: *const u8, secret_len: usize, temporary: bool, off_on_failure: bool, context: *mut c_void, reply: Reply,
) {
    let secret = (!secret.is_null() && secret_len <= 4096).then(|| unsafe { ak::slice_from_raw_parts(secret, secret_len) });
    let value = with_state(|s| match s.companion.unlock_for(s.platform, &s.store, secret, temporary) {
        Ok(count) => Ok(serde_json::json!({"ok":true,"count":count})),
        Err(message) => {
            if off_on_failure {
                let profile = s.store.electron_logins().1;
                let _ = s.store.set_electron_logins(false, profile.as_deref());
            }
            Err(message)
        }
    });
    reply_json(context, reply, &link_reply(value));
}

/// Ids and usernames saved for exactly the page's origin. Native menus only.
///
/// # Safety
/// `page` borrows `page_len` bytes. `reply` copies the answer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_link_logins(page: *const u8, page_len: usize, temporary: bool, context: *mut c_void, reply: Reply) {
    let value = match borrowed_str(page, page_len) {
        Some(page) => with_state(|s| s.companion.logins_for(s.platform, &s.store, page, temporary)),
        None => Err(companion::UNREADABLE),
    };
    reply_json(context, reply, &link_reply(value));
}

/// The fill payload for one login on exactly its own origin. Native page tool only.
///
/// # Safety
/// `id` and `page` borrow their lengths. `reply` copies the answer before
/// returning; Rust wipes its own copy of the JSON afterwards.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_link_fill(
    id: *const u8, id_len: usize, page: *const u8, page_len: usize, temporary: bool, context: *mut c_void, reply: Reply,
) {
    let result = match (borrowed_str(id, id_len), borrowed_str(page, page_len)) {
        (Some(id), Some(page)) => with_state(|s| s.companion.fill_for(s.platform, &s.store, id, page, temporary)),
        _ => Err(companion::UNREADABLE),
    };
    let text = match result {
        Ok((username, password)) => {
            use zeroize::Zeroizing;
            let quote = |text: &str| Zeroizing::new(serde_json::to_string(text).unwrap_or_default());
            let (username, password) = (quote(&username), quote(&password));
            let mut text = Zeroizing::new(String::with_capacity(username.len() + password.len() + 40));
            for part in [r#"{"ok":true,"username":"#, &username, r#","password":"#, &password, "}"] {
                text.push_str(part);
            }
            text
        }
        Err(message) => zeroize::Zeroizing::new(serde_json::json!({"ok":false,"message":message}).to_string()),
    };
    // SAFETY: The caller says so.
    unsafe { reply(context, text.as_ptr(), text.len()) };
}

fn password_reply(result: Result<serde_json::Value, &'static str>) -> serde_json::Value {
    result.unwrap_or_else(|message| serde_json::json!({"ok":false,"message":message}))
}

fn borrowed_secret_bytes<'a>(text: *const u8, length: usize) -> Option<&'a str> {
    if text.is_null() || length > 4096 {
        return None;
    }
    // SAFETY: The caller borrows `length` bytes for this call.
    std::str::from_utf8(unsafe { ak::slice_from_raw_parts(text, length) }).ok()
}

/// Epoch Next saved passwords status. Native-only; never dispatched from pages.
///
/// # Safety
/// `reply` copies the JSON answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_status(context: *mut c_void, reply: Reply) {
    let value = with_state(|s| match &s.notes {
        Some(store) => s.passwords.status(store),
        None => serde_json::json!({"state":"empty","slot":serde_json::Value::Null,"count":0}),
    });
    reply_json(context, reply, &value);
}

/// Unlocks Epoch Next's password store using a 32-byte key from Keychain.
///
/// # Safety
/// `slot` borrows 32 ASCII hex bytes; `key` borrows 32 key bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_unlock(
    slot: *const u8,
    slot_len: usize,
    key: *const u8,
    key_len: usize,
    create: bool,
) -> bool {
    if slot.is_null() || slot_len != 32 || key.is_null() || key_len != 32 {
        return false;
    }
    let Some(slot) = borrowed_str(slot, slot_len) else {
        return false;
    };
    let mut secret = zeroize::Zeroizing::new([0u8; 32]);
    secret.copy_from_slice(unsafe { ak::slice_from_raw_parts(key, key_len) });
    with_state(|s| match &s.notes {
        Some(store) => s.passwords.unlock(store, slot, secret, create).is_ok(),
        None => false,
    })
}

/// Stages a submitted form credential in Rust memory for an inline Save/Update prompt.
///
/// # Safety
/// `url`, `username`, and `password` borrow their lengths for this call; `password` is
/// copied into a `Zeroizing<String>` and never returned.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_stage_prompt(
    view_id: u64,
    url: *const u8,
    url_len: usize,
    username: *const u8,
    username_len: usize,
    password: *const u8,
    password_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let staged = match (
        borrowed_str(url, url_len),
        if username_len == 0 {
            Some("")
        } else {
            borrowed_str(username, username_len)
        },
        borrowed_secret_bytes(password, password_len),
    ) {
        (Some(url), Some(username), Some(password)) => {
            let pw = zeroize::Zeroizing::new(password.to_owned());
            with_state(|s| match &s.notes {
                Some(store) => s.passwords.stage_prompt(store, view_id, url, username, pw),
                None => serde_json::json!({"action":"none"}),
            })
        }
        _ => serde_json::json!({"action":"none"}),
    };
    reply_json(context, reply, &staged);
}

/// Commits a staged Save or Update password prompt.
///
/// # Safety
/// `token` borrows `token_len` bytes; `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_commit(
    token: *const u8,
    token_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let value = match borrowed_str(token, token_len) {
        Some(token) => with_state(|s| match &s.notes {
            Some(store) => s.passwords.commit(store, token),
            None => Err("Password store is unavailable"),
        }),
        None => Err("Invalid prompt token"),
    };
    reply_json(context, reply, &password_reply(value));
}

/// Records the staged prompt's exact origin on the "never for this site" list.
///
/// # Safety
/// `token` borrows `token_len` bytes; `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_never(
    token: *const u8,
    token_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let value = match borrowed_str(token, token_len) {
        Some(token) => with_state(|s| match &s.notes {
            Some(store) => s.passwords.add_never(store, token),
            None => Err("Password store is unavailable"),
        }),
        None => Err("Invalid prompt token"),
    };
    reply_json(context, reply, &password_reply(value));
}

/// Dismisses and wipes a pending save/update prompt by token.
///
/// # Safety
/// `token` borrows `token_len` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_dismiss(token: *const u8, token_len: usize) {
    if let Some(token) = borrowed_str(token, token_len) {
        with_state(|s| s.passwords.dismiss(token));
    }
}

/// Dismisses and wipes any pending save/update prompt belonging to `view_id`.
#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_passwords_dismiss_view(view_id: u64) {
    with_state(|s| s.passwords.dismiss_view(view_id));
}

/// Ids and usernames saved for exactly `page`'s origin. Native menus only.
///
/// # Safety
/// `page` borrows `page_len` bytes; `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_for_page(
    page: *const u8,
    page_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let value = match borrowed_str(page, page_len) {
        Some(page) => with_state(|s| s.passwords.for_page(page)),
        None => Err("Open a web page first"),
    };
    reply_json(context, reply, &password_reply(value));
}

/// The fill payload for one saved login on exactly its own origin. Native page tool only.
///
/// # Safety
/// `id` and `page` borrow their lengths. `reply` copies the answer before
/// returning; Rust wipes its own copy of the JSON afterwards.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_fill(
    id: *const u8,
    id_len: usize,
    page: *const u8,
    page_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let result = match (borrowed_str(id, id_len), borrowed_str(page, page_len)) {
        (Some(id), Some(page)) => with_state(|s| s.passwords.fill(id, page)),
        _ => Err("This saved password is no longer available"),
    };
    let text = match result {
        Ok((username, password)) => {
            use zeroize::Zeroizing;
            let quote = |text: &str| Zeroizing::new(serde_json::to_string(text).unwrap_or_default());
            let (username, password) = (quote(&username), quote(&password));
            let mut text = Zeroizing::new(String::with_capacity(username.len() + password.len() + 40));
            for part in [r#"{"ok":true,"username":"#, &username, r#","password":"#, &password, "}"] {
                text.push_str(part);
            }
            text
        }
        Err(message) => {
            zeroize::Zeroizing::new(serde_json::json!({"ok":false,"message":message}).to_string())
        }
    };
    // SAFETY: `reply` copies `text` before returning.
    unsafe { reply(context, text.as_ptr(), text.len()) };
}

/// Lists saved sites, usernames and never-list rows (never passwords).
///
/// # Safety
/// `reply` copies the JSON answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_list(context: *mut c_void, reply: Reply) {
    let value = with_state(|s| s.passwords.list());
    reply_json(context, reply, &password_reply(value));
}

/// Checks whether a login id exists in the unlocked password store without revealing it.
///
/// # Safety
/// `id` borrows `id_len` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_has_id(id: *const u8, id_len: usize) -> bool {
    borrowed_str(id, id_len).is_some_and(|id| with_state(|s| s.passwords.has_id(id)))
}

/// Reveals one saved password for the authenticated Passwords page bridge only.
///
/// # Safety
/// `id` borrows `id_len` bytes. `reply` copies the answer before returning; Rust wipes its copy.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_reveal(
    id: *const u8,
    id_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let result = match borrowed_str(id, id_len) {
        Some(id) => with_state(|s| s.passwords.reveal(id)),
        None => Err("This saved password is no longer available"),
    };
    let text = match result {
        Ok(password) => {
            use zeroize::Zeroizing;
            let quoted_pw = Zeroizing::new(serde_json::to_string(password.as_str()).unwrap_or_default());
            let mut text = Zeroizing::new(String::with_capacity(quoted_pw.len() + 32));
            for part in [r#"{"ok":true,"password":"#, &quoted_pw, "}"] {
                text.push_str(part);
            }
            text
        }
        Err(message) => {
            zeroize::Zeroizing::new(serde_json::json!({"ok":false,"message":message}).to_string())
        }
    };
    // SAFETY: `reply` copies `text` before returning.
    unsafe { reply(context, text.as_ptr(), text.len()) };
}

/// Deletes a saved login by id.
///
/// # Safety
/// `id` borrows `id_len` bytes; `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_delete(
    id: *const u8,
    id_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let value = match borrowed_str(id, id_len) {
        Some(id) => with_state(|s| match &s.notes {
            Some(store) => s.passwords.delete(store, id),
            None => Err("Password store is unavailable"),
        }),
        None => Err("This saved password is no longer available"),
    };
    reply_json(context, reply, &password_reply(value));
}

/// Removes an exact-origin entry from the "never for this site" list.
///
/// # Safety
/// `origin` borrows `origin_len` bytes; `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_delete_never(
    origin: *const u8,
    origin_len: usize,
    context: *mut c_void,
    reply: Reply,
) {
    let value = match borrowed_str(origin, origin_len) {
        Some(origin) => with_state(|s| match &s.notes {
            Some(store) => s.passwords.delete_never(store, origin),
            None => Err("Password store is unavailable"),
        }),
        None => Err("Site not found"),
    };
    reply_json(context, reply, &password_reply(value));
}

/// Moves a password vault this Mac can no longer read aside so saving can start again.
///
/// # Safety
/// `reply` copies the answer before returning.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_passwords_start_over(context: *mut c_void, reply: Reply) {
    let value = with_state(|s| match &s.notes {
        Some(store) => s.passwords.start_over(store),
        None => Err("Password store is unavailable"),
    });
    reply_json(context, reply, &password_reply(value));
}

/// # Safety
/// The browser supplies a native profile path and serialised JSON, both
/// borrowed for the indicated lengths until this synchronous call returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_write_preferences(
    path: *const u8, path_len: usize, data: *const u8, len: usize,
) -> i32 {
    if path.is_null() || data.is_null() {
        return libc::EINVAL;
    }
    // SAFETY: Both slices are borrowed only for this call.
    let path = unsafe { ak::slice_from_raw_parts(path, path_len) };
    let bytes = unsafe { ak::slice_from_raw_parts(data, len) };
    let Ok(name) = std::str::from_utf8(path) else {
        return libc::EINVAL;
    };
    match storage::write_preferences(std::path::Path::new(name), bytes) {
        Ok(()) => 0,
        Err(error) => error.raw_os_error().unwrap_or(libc::EIO),
    }
}

/// # Safety
/// Both non-null pointers borrow the given lengths for this call. The native
/// picker supplies the destination. It must not come from a renderer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_save_pdf(
    path: *const u8, path_len: usize, pdf: *const u8, len: usize,
) -> bool {
    if path.is_null() || path_len > 4096 || pdf.is_null() || len > paper::MAX_PDF {
        return false;
    }
    let dest = unsafe { ak::slice_from_raw_parts(path, path_len) };
    let bytes = unsafe { ak::slice_from_raw_parts(pdf, len) };
    std::str::from_utf8(dest).is_ok_and(|name| paper::save(name, bytes).is_ok())
}

/// # Safety
/// The UI lends a read-only BGRA image and a non-overlapping writable array
/// of up to 200 u32 page boundaries, both valid for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_paper_cuts(
    data: *const u8, length: usize, width: usize, height: usize, stride: usize,
    rows: usize, out: *mut u32, capacity: usize,
) -> usize {
    if data.is_null() || length > 128 * 1024 * 1024 || out.is_null() || capacity > 200 {
        return 0;
    }
    let pixels = unsafe { ak::slice_from_raw_parts(data, length) };
    let cuts = unsafe { ak::slice_from_raw_parts_mut(out, capacity) };
    paper::cuts(pixels, width, height, stride, rows, cuts)
}

/// # Safety
/// The caller lends a unique, writable interleaved buffer for this callback.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_audio_gain(
    samples: *mut f32,
    length: usize,
    channels: u32,
    rate: u32,
    current: f32,
    percent: u8,
) -> f32 {
    if samples.is_null() || length > isize::MAX as usize / size_of::<f32>() {
        return current;
    }
    let samples = unsafe { ak::slice_from_raw_parts_mut(samples, length) };
    audio::gain(samples, channels as usize, rate, current, percent)
}

/// # Safety
/// The caller owns a writable 2048-float ring and a separate, readable buffer
/// of interleaved floats. Neither is retained past the playback callback.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_audio_append(
    ring: *mut f32,
    capacity: usize,
    cursor: usize,
    samples: *const f32,
    length: usize,
    channels: usize,
) -> usize {
    if samples.is_null() || ring.is_null() || capacity != audio::N || length > isize::MAX as usize / size_of::<f32>() {
        return cursor;
    }
    let ring = unsafe { &mut *ring.cast::<[f32; audio::N]>() };
    let samples = unsafe { ak::slice_from_raw_parts(samples, length) };
    audio::append(ring, cursor, samples, channels)
}

/// # Safety
/// The caller supplies an immutable 2048-float snapshot and separate writable
/// space for 72 level bytes. Runs only on the control thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_audio_levels(
    ring: *const f32,
    capacity: usize,
    cursor: usize,
    rate: u32,
    output: *mut u8,
    size: usize,
) {
    if ring.is_null() || output.is_null() || capacity != audio::N || size != audio::FRAME {
        return;
    }
    let ring = unsafe { &*ring.cast::<[f32; audio::N]>() };
    let output = unsafe { &mut *output.cast::<[u8; audio::FRAME]>() };
    audio::analyze(ring, cursor, rate, output);
}

/// Receives an answer: the caller's `context`, then the answer as UTF-8 JSON.
pub type Reply = unsafe extern "C" fn(context: *mut c_void, text: *const u8, length: usize);

/// Receives a resolved address-bar destination: `url` and display `title` as UTF-8 bytes.
pub type BarReply = unsafe extern "C" fn(
    context: *mut c_void,
    url: *const u8,
    url_length: usize,
    title: *const u8,
    title_length: usize,
);

/// Receives a pushed event from Rust: `event` name and JSON `data` as UTF-8 bytes.
pub type EventSink = unsafe extern "C" fn(event: *const u8, event_length: usize, data: *const u8, data_length: usize);

/// Registers the C++ callback that fans Rust events out to open Epoch Next pages.
#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_set_event_sink(sink: EventSink) {
    let mut guard = event_sink_slot().lock().unwrap_or_else(|poison| poison.into_inner());
    *guard = Some(sink);
}

/// Clears the registered C++ event callback.
#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_clear_event_sink() {
    let mut guard = event_sink_slot().lock().unwrap_or_else(|poison| poison.into_inner());
    *guard = None;
}

/// Initializes Epoch Next's state from `data_dir`.
///
/// # Safety
/// `data_dir` points to `data_dir_length` UTF-8 bytes, or `data_dir_length` is zero.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_init(data_dir: *const u8, data_dir_length: usize) {
    // SAFETY: The caller says so.
    let bytes = unsafe { ak::slice_from_raw_parts(data_dir, data_dir_length) };
    let path = String::from_utf8_lossy(bytes);
    if !path.is_empty() {
        init(Path::new(path.as_ref()));
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_set_secret_store(available: bool) {
    with_state(|s| s.platform.secret_store = available);
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_secret_store_available() -> bool {
    with_state(|s| s.platform.secret_store)
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_electron_link_available() -> bool {
    with_state(|s| s.platform.electron_link())
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_quiet_launch() -> bool {
    quiet_launch()
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_set_quiet_launch(enabled: bool) -> bool {
    set_quiet_launch(enabled)
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_should_defer_background_job() -> bool {
    should_defer_background_job()
}

/// Notes a finished top-level page load. Returns true once when deferred background jobs should run.
///
/// # Safety
/// `url` points to `url_length` UTF-8 bytes, or `url_length` is zero.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_note_page_loaded(url: *const u8, url_length: usize) -> bool {
    // SAFETY: The caller says so.
    let bytes = unsafe { ak::slice_from_raw_parts(url, url_length) };
    let url = String::from_utf8_lossy(bytes);
    note_page_loaded(&url)
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_show_feedback_button_by_default() -> bool {
    false
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_shows_feedback_menu() -> bool {
    false
}

/// Passes `reply` the JSON answer to the message `name` with JSON `data`, before returning.
/// Returns false for a message Epoch Next does not know.
///
/// # Safety
/// `name` points to `name_length` bytes, `data` points to `data_length` bytes (or lengths are zero).
/// `reply` takes `context`, and copies the answer.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_answer(
    name: *const u8,
    name_length: usize,
    data: *const u8,
    data_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    // SAFETY: The caller says so.
    let name = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(name, name_length) });
    // SAFETY: The caller says so.
    let data = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(data, data_length) });
    let Some(text) = answer(&name, &data) else {
        return false;
    };
    // SAFETY: The caller says so.
    unsafe { reply(context, text.as_ptr(), text.len()) };
    true
}

/// Resolves address-bar `input` against Epoch Next's slash commands, site keywords, and bangs.
/// Passes `reply` the resolved URL and display title, and returns true; returns false when
/// Ladybird should handle `input` as before.
///
/// # Safety
/// `input` points to `input_length` UTF-8 bytes, or `input_length` is zero.
/// `reply` takes `context`, and copies `url` and `title`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_resolve_bar_input(
    input: *const u8,
    input_length: usize,
    context: *mut c_void,
    reply: BarReply,
) -> bool {
    // SAFETY: The caller says so.
    let input = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(input, input_length) });
    let Some(resolved) = resolve_bar_input(&input) else {
        return false;
    };
    // SAFETY: The caller says so.
    unsafe {
        reply(
            context,
            resolved.url.as_ptr(),
            resolved.url.len(),
            resolved.title.as_ptr(),
            resolved.title.len(),
        );
    }
    true
}

/// Check the browsing history index before scheduling any renderer work.
///
/// # Safety
/// `url` points to `length` bytes for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_page_has_highlights(url: *const u8, length: usize) -> bool {
    if url.is_null() || length == 0 || length > 4096 {
        return false;
    }
    let Ok(input) = std::str::from_utf8(unsafe { ak::slice_from_raw_parts(url, length) }) else {
        return false;
    };
    with_state(|s| s.notes.as_ref().is_some_and(|store| {
        s.highlights.lock().unwrap_or_else(|e| e.into_inner()).contains(store, input)
    }))
}

/// Whether `url` is one of Epoch Next's own new-tab addresses.
///
/// # Safety
/// `url` points to `url_length` UTF-8 bytes, or `url_length` is zero.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_is_home_url(url: *const u8, url_length: usize) -> bool {
    // SAFETY: The caller says so.
    let bytes = unsafe { ak::slice_from_raw_parts(url, url_length) };
    let url = String::from_utf8_lossy(bytes);
    is_home_url(&url)
}

/// Extracts bounded UTF-8 text and page counts from a local PDF file.
/// Passes `reply` a JSON object `{"text": ..., "shownPages": ..., "totalPages": ..., "truncated": ...}`
/// and returns true on success. Returns false on unreadable, symlinked, encrypted, empty, or oversized PDFs.
///
/// # Safety
/// `path` points to `path_length` UTF-8 bytes, or `path_length` is zero.
/// `reply` takes `context` and copies the JSON bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_extract_pdf_text(
    path: *const u8,
    path_length: usize,
    max_bytes: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    let bytes = unsafe { ak::slice_from_raw_parts(path, path_length) };
    let Ok(path) = std::str::from_utf8(bytes) else {
        return false;
    };
    let Some(json) = pdf::extract_pdf_text(path, max_bytes) else {
        return false;
    };
    unsafe { reply(context, json.as_ptr(), json.len()) };
    true
}

/// Passes `reply` the new-tab URL matching Epoch Next's Home setting when `current_url` is one of Epoch Next's
/// own home addresses and needs updating. Returns false when no update is needed.
///
/// # Safety
/// `current_url` points to `current_url_length` UTF-8 bytes, or `current_url_length` is zero.
/// `reply` takes `context`, and copies the URL.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_synced_new_tab_url(
    current_url: *const u8,
    current_url_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    // SAFETY: The caller says so.
    let bytes = unsafe { ak::slice_from_raw_parts(current_url, current_url_length) };
    let current_url = String::from_utf8_lossy(bytes);
    let Some(next_url) = synced_new_tab_url(&current_url) else {
        return false;
    };
    // SAFETY: The caller says so.
    unsafe { reply(context, next_url.as_ptr(), next_url.len()) };
    true
}

/// Rewrites `url` to an AI-free search results page when Chat is switched off on disk.
/// Passes `reply` the rewritten URL and returns true; returns false when Chat is enabled or `url` is unchanged.
///
/// # Safety
/// `url` points to `url_length` UTF-8 bytes, or `url_length` is zero.
/// `reply` takes `context`, and copies the URL.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_no_ai_search_url(
    url: *const u8,
    url_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    // SAFETY: The caller says so.
    let bytes = unsafe { ak::slice_from_raw_parts(url, url_length) };
    let url = String::from_utf8_lossy(bytes);
    let Some(rewritten) = no_ai_search_url(&url) else {
        return false;
    };
    // SAFETY: The caller says so.
    unsafe { reply(context, rewritten.as_ptr(), rewritten.len()) };
    true
}

/// Unwraps Google, Bing, and DuckDuckGo search redirect wrappers.
///
/// # Safety
/// `url` points to `url_length` UTF-8 bytes, or `url_length` is zero.
/// `reply` takes `context` and copies the unwrapped URL.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_ai_marked_unwrap_url(
    url: *const u8,
    url_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    let bytes = unsafe { ak::slice_from_raw_parts(url, url_length) };
    let url = String::from_utf8_lossy(bytes);
    let unwrapped = ai_marked_unwrap_url(&url);
    unsafe { reply(context, unwrapped.as_ptr(), unwrapped.len()) };
    true
}

/// Returns the per-document AI-marked hiding policy JSON, or false when disabled/ineligible.
///
/// # Safety
/// `frame_url`, `top_url`, and `user_sites_json` point to their declared lengths of UTF-8 bytes.
/// `reply` takes `context` and copies the JSON bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_ai_marked_policy_json(
    frame_url: *const u8,
    frame_url_length: usize,
    top_url: *const u8,
    top_url_length: usize,
    enabled: bool,
    user_sites_json: *const u8,
    user_sites_json_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    let frame_url = String::from_utf8_lossy(unsafe {
        ak::slice_from_raw_parts(frame_url, frame_url_length)
    });
    let top_url = String::from_utf8_lossy(unsafe {
        ak::slice_from_raw_parts(top_url, top_url_length)
    });
    let user_sites_raw = String::from_utf8_lossy(unsafe {
        ak::slice_from_raw_parts(user_sites_json, user_sites_json_length)
    });
    let user_sites: Vec<String> = serde_json::from_str(&user_sites_raw).unwrap_or_default();
    let Some(json) = ai_marked_policy_json(&frame_url, &top_url, enabled, &user_sites) else {
        return false;
    };
    unsafe { reply(context, json.as_ptr(), json.len()) };
    true
}

/// Returns the search engine identifier ("google", "bing", or "ddg") for `url`, if any.
///
/// # Safety
/// `url` points to `url_length` UTF-8 bytes, or `url_length` is zero.
/// `reply` takes `context` and copies the identifier.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_ai_marked_search_engine(
    url: *const u8,
    url_length: usize,
    context: *mut c_void,
    reply: Reply,
) -> bool {
    let url = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(url, url_length) });
    let Some(engine) = ai_marked_search_engine(&url) else {
        return false;
    };
    unsafe { reply(context, engine.as_ptr(), engine.len()) };
    true
}

/// Registers host overrides for AI-marked content tests.
///
/// # Safety
/// All pointer/length pairs point to valid UTF-8 slices for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn epoch_core_set_ai_marked_test_hosts(
    search_host: *const u8,
    search_host_length: usize,
    search_engine: *const u8,
    search_engine_length: usize,
    platform_host: *const u8,
    platform_host_length: usize,
    platform_target: *const u8,
    platform_target_length: usize,
) {
    let str_of = |ptr: *const u8, len: usize| -> String {
        String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(ptr, len) }).into_owned()
    };
    ai_marked::set_test_hosts(
        &str_of(search_host, search_host_length),
        &str_of(search_engine, search_engine_length),
        &str_of(platform_host, platform_host_length),
        &str_of(platform_target, platform_target_length),
    );
}

#[unsafe(no_mangle)]
pub extern "C" fn epoch_core_clear_ai_marked_test_hosts() {
    ai_marked::clear_test_hosts();
}

#[cfg(test)]
mod tests {
    use super::*;

    static PROFILE: Mutex<()> = Mutex::new(());

    #[test]
    fn profile_change_invalidates_unredeemed_research_drafts_and_active_sessions() {
        use serde_json::{Value, json};
        let _lock = PROFILE.lock().unwrap();
        let dir = std::env::temp_dir().join(format!("epoch-profile-{}", uuid::Uuid::new_v4()));
        std::fs::create_dir_all(&dir).unwrap();
        let request = |method: &str, data: Value| {
            let reply = answer(method, &data.to_string()).unwrap();
            serde_json::from_str::<Value>(&reply).unwrap()
        };
        init(&dir.join("first"));
        let first = request("research:draft", json!({"goal":"First private question"}));
        let other = request("research:draft", json!({"goal":"Other private question"}));
        assert!(other["id"].is_string());
        let page = request("research:init", json!({"draft":first["id"],"owner":1}));
        assert_eq!(page["goal"], "First private question");
        init(&dir.join("second"));
        assert_eq!(request("research:init", json!({"owner":1}))["goal"], "");
        assert_eq!(request("research:init", json!({"owner":2,"draft":other["id"]}))["goal"], "");
        std::fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn hello_names_the_core_and_its_version() {
        let reply = answer("hello", "null").unwrap();
        let text: String = serde_json::from_str(&reply).unwrap();
        assert_eq!(text, concat!("Epoch Next core ", env!("CARGO_PKG_VERSION"), " is running"));
    }

    #[test]
    fn unknown_messages_have_no_answer() {
        assert_eq!(answer("unknown", "null"), None);
    }

    #[test]
    fn quiet_launch_defers_until_first_http_or_https_page() {
        let _lock = PROFILE.lock().unwrap();
        let dir = std::env::temp_dir().join(format!("epoch-core-quiet-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();

        init(&dir);
        assert!(should_defer_background_job());
        assert!(!note_page_loaded("about:newtab"));
        assert!(should_defer_background_job());
        assert!(note_page_loaded("http://127.0.0.1:8080/page"));
        assert!(!should_defer_background_job());
        assert!(!note_page_loaded("https://example.com/"));

        set_quiet_launch(false);
        init(&dir);
        assert!(!should_defer_background_job());
        assert!(!note_page_loaded("https://example.com/"));

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn set_epoch_settings_emits_event_to_registered_sink() {
        let _lock = PROFILE.lock().unwrap();
        static RECORDED: OnceLock<Mutex<Vec<(String, String)>>> = OnceLock::new();

        unsafe extern "C" fn capture(event: *const u8, event_len: usize, data: *const u8, data_len: usize) {
            let event = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(event, event_len) }).into_owned();
            let data = String::from_utf8_lossy(unsafe { ak::slice_from_raw_parts(data, data_len) }).into_owned();
            RECORDED
                .get_or_init(|| Mutex::new(Vec::new()))
                .lock()
                .unwrap()
                .push((event, data));
        }

        let dir = std::env::temp_dir().join(format!("epoch-core-events-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();

        init(&dir);
        RECORDED.get_or_init(|| Mutex::new(Vec::new())).lock().unwrap().clear();
        epoch_core_set_event_sink(capture);

        let reply = answer("setEpochSettings", r#"{"home":"road"}"#).unwrap();
        let parsed: serde_json::Value = serde_json::from_str(&reply).unwrap();
        assert_eq!(parsed["home"], "road");

        // Validation failure does not emit an event.
        let bad_reply = answer("setEpochSettings", r#"{"home":"not-a-design"}"#).unwrap();
        let bad_parsed: serde_json::Value = serde_json::from_str(&bad_reply).unwrap();
        assert!(bad_parsed["error"].is_string());

        epoch_core_clear_event_sink();

        let events = RECORDED.get().unwrap().lock().unwrap().clone();
        assert_eq!(events.len(), 1);
        assert_eq!(events[0].0, "epoch:settings-changed");
        let event_json: serde_json::Value = serde_json::from_str(&events[0].1).unwrap();
        assert_eq!(event_json["home"], "road");

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn no_ai_search_url_reads_chat_account_from_disk_without_stale_cache() {
        let _lock = PROFILE.lock().unwrap();
        let dir = std::env::temp_dir().join(format!("epoch-core-noai-{}", uuid::Uuid::new_v4()));
        std::fs::create_dir_all(&dir).unwrap();
        init(&dir);

        let query = "https://www.google.com/search?q=cats";
        let expected = "https://www.google.com/search?q=cats&udm=14";

        // 1. Missing account file => AI off => rewrite applies.
        assert_eq!(no_ai_search_url(query).as_deref(), Some(expected));

        // Populate Chat's in-memory cache with enabled=false (simulating Hub process cache).
        let reply: serde_json::Value = serde_json::from_str(&answer("chat:enabled", "{}").unwrap()).unwrap();
        assert_eq!(reply, serde_json::json!({ "ok": true, "enabled": false })); // the key order depends on the other crates in the build

        // 2. Write enabled=true via a separate Chat instance (simulating UI process toggling Chat) without touching Hub cache.
        let store = storage::Store::new(&dir);
        let mut ui_chat = chat::Chat::default();
        ui_chat.call(&store, "enable", &serde_json::json!({ "enabled": true })).unwrap();
        assert_eq!(no_ai_search_url(query), None);

        // 3. Write enabled=false to disk => rewrite applies again.
        ui_chat.call(&store, "enable", &serde_json::json!({ "enabled": false })).unwrap();
        assert_eq!(no_ai_search_url(query).as_deref(), Some(expected));

        // 4. Invalid account file => AI off => rewrite applies.
        let valid_bytes = std::fs::read(dir.join("chat/account.json")).unwrap();
        store.write_bytes_no_backup("chat/account.json", b"{not valid json").unwrap();
        assert_eq!(no_ai_search_url(query).as_deref(), Some(expected));

        // 5. Unreadable account file (e.g. symlink refused by storage::Store) => AI off => rewrite applies.
        #[cfg(unix)]
        {
            let mut enabled_json: serde_json::Value = serde_json::from_slice(&valid_bytes).unwrap();
            enabled_json["enabled"] = serde_json::json!(true);
            let account_path = dir.join("chat/account.json");
            let outside = dir.join("outside.json");
            std::fs::write(&outside, serde_json::to_vec(&enabled_json).unwrap()).unwrap();
            std::fs::remove_file(&account_path).unwrap();
            std::os::unix::fs::symlink(&outside, &account_path).unwrap();
            assert_eq!(no_ai_search_url(query).as_deref(), Some(expected));
        }

        let _ = std::fs::remove_dir_all(&dir);
    }
}
