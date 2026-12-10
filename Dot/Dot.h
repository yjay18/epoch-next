/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/StringView.h>
#include <Dot/Core/Export.h>

namespace Dot {

// Initializes Dot's settings store in the profile's data directory.
DOT_API void init(StringView data_directory);

DOT_API bool quiet_launch();
DOT_API bool set_quiet_launch(bool);

// Quiet-launch gate for automatic background jobs.
DOT_API bool should_defer_background_job();
DOT_API bool note_page_loaded(StringView url);

// Minimal-start defaults.
DOT_API bool show_feedback_button_by_default();
DOT_API bool shows_feedback_menu();

// What Dot's Rust core answers the message `name` (with JSON `data`) from one of Dot's pages with, if it knows the message.
DOT_API Optional<JsonValue> answer(StringView name, JsonValue const& data = {});

}
