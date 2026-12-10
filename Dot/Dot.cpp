/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Dot.h>
#include <DotCoreFFI.h>

namespace Dot {

void init(StringView data_directory)
{
    FFI::dot_core_init(data_directory.bytes().data(), data_directory.length());
}

bool quiet_launch()
{
    return FFI::dot_core_quiet_launch();
}

bool set_quiet_launch(bool enabled)
{
    return FFI::dot_core_set_quiet_launch(enabled);
}

bool should_defer_background_job()
{
    return FFI::dot_core_should_defer_background_job();
}

bool note_page_loaded(StringView url)
{
    return FFI::dot_core_note_page_loaded(url.bytes().data(), url.length());
}

bool show_feedback_button_by_default()
{
    return FFI::dot_core_show_feedback_button_by_default();
}

bool shows_feedback_menu()
{
    return FFI::dot_core_shows_feedback_menu();
}

Optional<BarResolution> resolve_bar_input(StringView input)
{
    Optional<BarResolution> result;
    auto reply = [](void* context, u8 const* url, size_t url_length, u8 const* title, size_t title_length) {
        *static_cast<Optional<BarResolution>*>(context) = BarResolution {
            .url = String::from_utf8_with_replacement_character(ReadonlyBytes { url, url_length }),
            .title = String::from_utf8_with_replacement_character(ReadonlyBytes { title, title_length }),
        };
    };
    if (!FFI::dot_core_resolve_bar_input(input.bytes().data(), input.bytes().size(), &result, reply))
        return {};
    return result;
}

bool is_home_url(StringView url)
{
    return FFI::dot_core_is_home_url(url.bytes().data(), url.bytes().size());
}

Optional<String> synced_new_tab_url(StringView current_url)
{
    Optional<String> result;
    auto reply = [](void* context, u8 const* text, size_t length) {
        *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
    };
    if (!FFI::dot_core_synced_new_tab_url(current_url.bytes().data(), current_url.bytes().size(), &result, reply))
        return {};
    return result;
}

Optional<JsonValue> answer(StringView name, JsonValue const& data)
{
    auto data_json = data.serialized();
    Optional<String> raw;
    auto reply = [](void* context, u8 const* text, size_t length) {
        *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
    };
    if (!FFI::dot_core_answer(name.bytes().data(), name.bytes().size(), data_json.bytes().data(), data_json.bytes().size(), &raw, reply) || !raw.has_value())
        return {};
    auto parsed = JsonValue::from_string(*raw);
    if (parsed.is_error())
        return {};
    return parsed.release_value();
}

}
