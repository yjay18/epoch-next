/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <Epoch/Core/Export.h>

namespace Epoch {

using NotesExportPicker = Function<Optional<String>(bool folder)>;
using PageMessageSender = Function<void(String const& name, JsonValue const& data)>;

struct BarResolution {
    String url;
    String title;
};

// Initializes Epoch Next's settings store in the profile's data directory.
EPOCH_API void init(StringView data_directory);
EPOCH_API void set_secret_store_available(bool);
EPOCH_API bool secret_store_available();
EPOCH_API bool electron_link_available();

// Binary key material stays on the native side. Returns an asynchronous job ID.
EPOCH_API u64 unlock_recall(StringView slot, ReadonlyBytes key, bool create, u64 owner);
EPOCH_API bool unlock_memories(StringView slot, ReadonlyBytes key, bool create, u64 owner);
EPOCH_API ErrorOr<void> write_preferences(StringView path, ReadonlyBytes json);
EPOCH_API bool save_pdf(StringView destination, ReadonlyBytes pdf);
EPOCH_API size_t page_cuts(ReadonlyBytes pixels, size_t width, size_t height, size_t stride, size_t rows, Span<u32> cuts);

// Epoch Browser logins. Every function here is native-only: no page message reaches them.
// `KeychainReader` reads another app's generic password by service and answers on the UI thread.
using KeychainReader = Function<void(String const& service, Function<void(Optional<ByteBuffer>)>)>;
struct LinkCaller {
    bool settings_page { false }; // Regular-window about:epoch-settings only.
    bool activated { false };     // Consumed user activation for this call.
    bool temporary { false };
};
EPOCH_API JsonObject link_status(bool temporary);
EPOCH_API void begin_link_unlock(bool temporary, bool off_on_failure, KeychainReader const&, Function<void(JsonObject)> done);
EPOCH_API JsonObject link_logins(StringView page, bool temporary);
// The only call that returns a password: {ok, username, password} for exactly `page`'s origin.
EPOCH_API JsonObject link_fill(StringView id, StringView page, bool temporary);
// Answers `link:status`, `link:enable` and `link:disable` from the settings page.
EPOCH_API JsonObject link_page_call(StringView method, JsonObject const& data, LinkCaller, KeychainReader const&);

// Epoch Next saved passwords. Every function here is native-only: no page message reaches them.
EPOCH_API JsonObject passwords_status();
EPOCH_API bool passwords_unlock(StringView slot, ReadonlyBytes key, bool create);
EPOCH_API JsonObject passwords_stage_prompt(u64 view_id, StringView url, StringView username, ReadonlyBytes password);
EPOCH_API JsonObject passwords_commit(StringView token);
EPOCH_API JsonObject passwords_never(StringView token);
EPOCH_API void passwords_dismiss(StringView token);
EPOCH_API void passwords_dismiss_view(u64 view_id);
EPOCH_API JsonObject passwords_for_page(StringView page);
// Returns {ok, username, password} for one login matching `page`'s exact origin.
EPOCH_API JsonObject passwords_fill(StringView id, StringView page);
EPOCH_API JsonObject passwords_list();
EPOCH_API bool passwords_has_id(StringView id);
// Returns {ok, password} for the authenticated Passwords page bridge only.
EPOCH_API JsonObject passwords_reveal(StringView id);
EPOCH_API JsonObject passwords_delete(StringView id);
EPOCH_API JsonObject passwords_delete_never(StringView origin);
// Moves an unreadable vault aside (kept as vault.dnp.bad); refuses while it is readable.
EPOCH_API JsonObject passwords_start_over();

EPOCH_API bool quiet_launch();
EPOCH_API bool set_quiet_launch(bool);

// Quiet-launch gate for automatic background jobs.
EPOCH_API bool should_defer_background_job();
EPOCH_API bool note_page_loaded(StringView url);

// Minimal-start defaults.
EPOCH_API bool show_feedback_button_by_default();
EPOCH_API bool shows_feedback_menu();

// Resolves bangs, site keywords, and slash commands typed in the address bar.
EPOCH_API Optional<BarResolution> resolve_bar_input(StringView input);

// Home new-tab URL helpers (`about:newtab` or `about:newtab?design=<id>`).
EPOCH_API bool is_home_url(StringView url);
EPOCH_API Optional<String> synced_new_tab_url(StringView current_url);

// Rewrites top-level search URLs to their AI-free pages while Chat is off.
EPOCH_API Optional<String> no_ai_search_url(StringView url);

// AI-marked content hiding policy and redirect unwrapping.
EPOCH_API String ai_marked_unwrap_url(StringView url);
EPOCH_API Optional<String> ai_marked_policy_json(StringView frame_url, StringView top_url, bool enabled, ReadonlySpan<String> user_sites);
EPOCH_API Optional<String> ai_marked_search_engine(StringView url);
EPOCH_API void set_ai_marked_test_hosts(StringView search_host, StringView search_engine, StringView platform_host, StringView platform_target);
EPOCH_API void clear_ai_marked_test_hosts();

// What Epoch Next's Rust core answers the message `name` (with JSON `data`) from one of Epoch Next's pages with, if it knows the message.
EPOCH_API Optional<JsonValue> answer(StringView name, JsonValue const& data = {});

// Registers an open Epoch Next page to receive events pushed by Rust (`epoch:event`). Returns a token for unregistering.
EPOCH_API u64 register_page_sender(PageMessageSender);
EPOCH_API void unregister_page_sender(u64 token);

// Pushes an event to every open Epoch Next page as a `epoch:event` message (`{ event, data }`).
EPOCH_API void broadcast_event(StringView event, JsonValue const& data);

// Replies to Notes and Draw calls when the originating page is private.
EPOCH_API bool refuse_private_notes_call(StringView name, JsonValue const& data, PageMessageSender const& send);

EPOCH_API void dispatch_reading_message(StringView, JsonValue const&, bool is_private, PageMessageSender const&);

// Dispatches an incoming WebUI message (generic `epoch:call` with request id, or a legacy direct message) to Rust
// and sends any reply through `send`. Unknown `epoch:call` methods reply with an error, never hang.
EPOCH_API bool dispatch_page_message(StringView name, JsonValue const& data, PageMessageSender const& send, NotesExportPicker const& pick_export_path = {});

}
