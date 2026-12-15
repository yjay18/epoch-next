/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <Dot/Core/Export.h>

namespace Dot {

using NotesExportPicker = Function<Optional<String>(bool folder)>;
using PageMessageSender = Function<void(String const& name, JsonValue const& data)>;

struct BarResolution {
    String url;
    String title;
};

// Initializes Epoch Next's settings store in the profile's data directory.
DOT_API void init(StringView data_directory);

// Binary key material stays on the native side. Returns an asynchronous job ID.
DOT_API u64 unlock_recall(StringView slot, ReadonlyBytes key, bool create, u64 owner);
DOT_API bool unlock_memories(StringView slot, ReadonlyBytes key, bool create, u64 owner);
DOT_API ErrorOr<void> write_preferences(StringView path, ReadonlyBytes json);
DOT_API bool save_pdf(StringView destination, ReadonlyBytes pdf);
DOT_API size_t page_cuts(ReadonlyBytes pixels, size_t width, size_t height, size_t stride, size_t rows, Span<u32> cuts);

// Epoch Browser logins. Every function here is native-only: no page message reaches them.
// `KeychainReader` reads another app's generic password by service and answers on the UI thread.
using KeychainReader = Function<void(String const& service, Function<void(Optional<ByteBuffer>)>)>;
struct LinkCaller {
    bool settings_page { false }; // Regular-window about:epoch-settings only.
    bool activated { false };     // Consumed user activation for this call.
    bool temporary { false };
};
DOT_API JsonObject link_status(bool temporary);
DOT_API void begin_link_unlock(bool temporary, bool off_on_failure, KeychainReader const&, Function<void(JsonObject)> done);
DOT_API JsonObject link_logins(StringView page, bool temporary);
// The only call that returns a password: {ok, username, password} for exactly `page`'s origin.
DOT_API JsonObject link_fill(StringView id, StringView page, bool temporary);
// Answers `link:status`, `link:enable` and `link:disable` from the settings page.
DOT_API JsonObject link_page_call(StringView method, JsonObject const& data, LinkCaller, KeychainReader const&);

DOT_API bool quiet_launch();
DOT_API bool set_quiet_launch(bool);

// Quiet-launch gate for automatic background jobs.
DOT_API bool should_defer_background_job();
DOT_API bool note_page_loaded(StringView url);

// Minimal-start defaults.
DOT_API bool show_feedback_button_by_default();
DOT_API bool shows_feedback_menu();

// Resolves bangs, site keywords, and slash commands typed in the address bar.
DOT_API Optional<BarResolution> resolve_bar_input(StringView input);

// Home new-tab URL helpers (`about:newtab` or `about:newtab?design=<id>`).
DOT_API bool is_home_url(StringView url);
DOT_API Optional<String> synced_new_tab_url(StringView current_url);

// What Epoch Next's Rust core answers the message `name` (with JSON `data`) from one of Epoch Next's pages with, if it knows the message.
DOT_API Optional<JsonValue> answer(StringView name, JsonValue const& data = {});

// Registers an open Epoch Next page to receive events pushed by Rust (`dot:event`). Returns a token for unregistering.
DOT_API u64 register_page_sender(PageMessageSender);
DOT_API void unregister_page_sender(u64 token);

// Pushes an event to every open Epoch Next page as a `dot:event` message (`{ event, data }`).
DOT_API void broadcast_event(StringView event, JsonValue const& data);

// Replies to Notes and Draw calls when the originating page is private.
DOT_API bool refuse_private_notes_call(StringView name, JsonValue const& data, PageMessageSender const& send);

DOT_API void dispatch_reading_message(StringView, JsonValue const&, bool is_private, PageMessageSender const&);

// Dispatches an incoming WebUI message (generic `dot:call` with request id, or a legacy direct message) to Rust
// and sends any reply through `send`. Unknown `dot:call` methods reply with an error, never hang.
DOT_API bool dispatch_page_message(StringView name, JsonValue const& data, PageMessageSender const& send, NotesExportPicker const& pick_export_path = {});

}
