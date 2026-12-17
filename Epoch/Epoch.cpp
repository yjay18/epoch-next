/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <AK/Vector.h>
#include <AK/ThreadID.h>
#include <Epoch/ChatPdf.h>
#include <Epoch/Epoch.h>
#include <Epoch/Highlights/Storage.h>
#include <Epoch/Spectrum.h>
#include <EpochCoreFFI.h>

namespace Epoch {

bool page_has_highlights(StringView url)
{
    return FFI::epoch_core_page_has_highlights(url.bytes().data(), url.length());
}

ErrorOr<void> write_preferences(StringView path, ReadonlyBytes json)
{
    if (auto error = FFI::epoch_core_write_preferences(path.bytes().data(), path.length(), json.data(), json.size()))
        return Error::from_errno(error);
    return {};
}

bool save_pdf(StringView destination, ReadonlyBytes pdf)
{
    return FFI::epoch_core_save_pdf(destination.bytes().data(), destination.length(), pdf.data(), pdf.size());
}

size_t page_cuts(ReadonlyBytes pixels, size_t width, size_t height, size_t stride, size_t rows, Span<u32> cuts)
{
    return FFI::epoch_core_paper_cuts(pixels.data(), pixels.size(), width, height, stride, rows, cuts.data(), cuts.size());
}

Optional<String> pdf_text_json(StringView path, size_t max_bytes)
{
    Optional<String> raw;
    auto reply = [](void* context, u8 const* text, size_t length) {
        *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
    };
    if (!FFI::epoch_core_extract_pdf_text(path.bytes().data(), path.bytes().size(), max_bytes, &raw, reply))
        return {};
    return raw;
}

Optional<PdfExtract> extract_pdf_text_portable(StringView path, size_t max_bytes)
{
    auto raw = pdf_text_json(path, max_bytes);
    if (!raw.has_value())
        return {};
    return parse_pdf_extract(*raw);
}

Optional<PdfExtract> parse_pdf_extract(StringView json)
{
    auto parsed = JsonValue::from_string(json);
    if (parsed.is_error() || !parsed.value().is_object())
        return {};
    auto const& obj = parsed.value().as_object();
    auto text = obj.get_string("text"sv);
    if (!text.has_value() || text->is_empty())
        return {};
    return PdfExtract {
        .text = *text,
        .shown_pages = obj.get_integer<u32>("shownPages"sv).value_or(0),
        .total_pages = obj.get_integer<u32>("totalPages"sv).value_or(0),
        .truncated = obj.get_bool("truncated"sv).value_or(false),
    };
}

u64 unlock_recall(StringView slot, ReadonlyBytes key, bool create, u64 owner)
{
    return FFI::epoch_core_recall_unlock(slot.bytes().data(), slot.length(), key.data(), key.size(), create, owner);
}

bool unlock_memories(StringView slot, ReadonlyBytes key, bool create, u64 owner)
{
    return FFI::epoch_core_memory_unlock(slot.bytes().data(), slot.length(), key.data(), key.size(), create, owner);
}

void PlaybackGain::set(u8 target, bool playing)
{
    percent = target;
    if (!playing)
        current = static_cast<float>(target) / 100.0f;
}

void PlaybackGain::apply(Span<float> samples, u32 channels, u32 rate)
{
    current = FFI::epoch_core_audio_gain(samples.data(), samples.size(), channels, rate, current, percent);
}

void PlaybackWindow::append(ReadonlySpan<float> samples, u32 channels)
{
    m_cursor = FFI::epoch_core_audio_append(m_ring.data(), m_ring.size(), m_cursor, samples.data(), samples.size(), channels);
}

ByteString PlaybackWindow::levels(u32 rate) const
{
    Array<u8, 72> bytes {};
    FFI::epoch_core_audio_levels(m_ring.data(), m_ring.size(), m_cursor, rate, bytes.data(), bytes.size());
    return ByteString::copy(bytes.span());
}

static HashMap<u64, PageMessageSender>& page_senders()
{
    static NeverDestroyed<HashMap<u64, PageMessageSender>> s_senders;
    return *s_senders;
}

static auto const s_ui_thread = AK::ThreadID::current();

static u64 s_next_sender_token { 1 };

static void rust_event_sink(u8 const* event, size_t event_length, u8 const* data, size_t data_length)
{
    auto event_name = String::from_utf8_with_replacement_character(ReadonlyBytes { event, event_length });
    auto raw_data = StringView { reinterpret_cast<char const*>(data), data_length };
    auto parsed = JsonValue::from_string(raw_data);
    broadcast_event(event_name, parsed.is_error() ? JsonValue {} : parsed.release_value());
}

void init(StringView data_directory)
{
    FFI::epoch_core_init(data_directory.bytes().data(), data_directory.length());
}

void set_secret_store_available(bool available)
{
    FFI::epoch_core_set_secret_store(available);
}

bool secret_store_available()
{
    return FFI::epoch_core_secret_store_available();
}

bool electron_link_available()
{
    return FFI::epoch_core_electron_link_available();
}

bool quiet_launch()
{
    return FFI::epoch_core_quiet_launch();
}

bool set_quiet_launch(bool enabled)
{
    return FFI::epoch_core_set_quiet_launch(enabled);
}

bool should_defer_background_job()
{
    return FFI::epoch_core_should_defer_background_job();
}

bool note_page_loaded(StringView url)
{
    return FFI::epoch_core_note_page_loaded(url.bytes().data(), url.length());
}

bool show_feedback_button_by_default()
{
    return FFI::epoch_core_show_feedback_button_by_default();
}

bool shows_feedback_menu()
{
    return FFI::epoch_core_shows_feedback_menu();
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
    if (!FFI::epoch_core_resolve_bar_input(input.bytes().data(), input.bytes().size(), &result, reply))
        return {};
    return result;
}

bool is_home_url(StringView url)
{
    return FFI::epoch_core_is_home_url(url.bytes().data(), url.bytes().size());
}

static void write_string_reply(void* context, u8 const* text, size_t length)
{
    *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
}

Optional<String> synced_new_tab_url(StringView current_url)
{
    Optional<String> result;
    if (!FFI::epoch_core_synced_new_tab_url(current_url.bytes().data(), current_url.bytes().size(), &result, write_string_reply))
        return {};
    return result;
}

Optional<String> no_ai_search_url(StringView url)
{
    Optional<String> result;
    if (!FFI::epoch_core_no_ai_search_url(url.bytes().data(), url.bytes().size(), &result, write_string_reply))
        return {};
    return result;
}

String ai_marked_unwrap_url(StringView url)
{
    Optional<String> result;
    if (!FFI::epoch_core_ai_marked_unwrap_url(url.bytes().data(), url.bytes().size(), &result, write_string_reply) || !result.has_value())
        return String::from_utf8_with_replacement_character(url.bytes());
    return result.release_value();
}

Optional<String> ai_marked_policy_json(StringView frame_url, StringView top_url, bool enabled, ReadonlySpan<String> user_sites)
{
    JsonArray sites;
    sites.ensure_capacity(user_sites.size());
    for (auto const& site : user_sites)
        sites.must_append(site);
    auto sites_json = sites.serialized();
    Optional<String> result;
    if (!FFI::epoch_core_ai_marked_policy_json(
            frame_url.bytes().data(), frame_url.bytes().size(),
            top_url.bytes().data(), top_url.bytes().size(),
            enabled,
            sites_json.bytes().data(), sites_json.bytes().size(),
            &result, write_string_reply)) {
        return {};
    }
    return result;
}

Optional<String> ai_marked_search_engine(StringView url)
{
    Optional<String> result;
    if (!FFI::epoch_core_ai_marked_search_engine(url.bytes().data(), url.bytes().size(), &result, write_string_reply))
        return {};
    return result;
}

void set_ai_marked_test_hosts(StringView search_host, StringView search_engine, StringView platform_host, StringView platform_target)
{
    FFI::epoch_core_set_ai_marked_test_hosts(
        search_host.bytes().data(), search_host.bytes().size(),
        search_engine.bytes().data(), search_engine.bytes().size(),
        platform_host.bytes().data(), platform_host.bytes().size(),
        platform_target.bytes().data(), platform_target.bytes().size());
}

void clear_ai_marked_test_hosts()
{
    FFI::epoch_core_clear_ai_marked_test_hosts();
}

Optional<JsonValue> answer(StringView name, JsonValue const& data)
{
    auto data_json = data.serialized();
    Optional<String> raw;
    auto reply = [](void* context, u8 const* text, size_t length) {
        *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
    };
    if (!FFI::epoch_core_answer(name.bytes().data(), name.bytes().size(), data_json.bytes().data(), data_json.bytes().size(), &raw, reply) || !raw.has_value())
        return {};
    auto parsed = JsonValue::from_string(*raw);
    if (parsed.is_error())
        return {};
    return parsed.release_value();
}

u64 register_page_sender(PageMessageSender sender)
{
    auto& senders = page_senders();
    if (senders.is_empty())
        FFI::epoch_core_set_event_sink(rust_event_sink);
    auto token = s_next_sender_token++;
    senders.set(token, move(sender));
    return token;
}

void unregister_page_sender(u64 token)
{
    auto& senders = page_senders();
    senders.remove(token);
    if (senders.is_empty())
        FFI::epoch_core_clear_event_sink();
}

void broadcast_event(StringView event, JsonValue const& data)
{
    // Page senders belong to the UI thread.
    VERIFY(AK::ThreadID::current() == s_ui_thread);
    auto& senders = page_senders();
    if (senders.is_empty())
        return;

    JsonObject payload;
    payload.set("event"sv, String::from_utf8_with_replacement_character(event.bytes()));
    payload.set("data"sv, data);
    JsonValue message { move(payload) };

    Vector<u64> tokens;
    tokens.ensure_capacity(senders.size());
    for (auto const& [token, _] : senders)
        tokens.unchecked_append(token);

    auto const event_message_name = "epoch:event"_string;
    for (auto token : tokens) {
        if (auto sender = senders.get(token); sender.has_value())
            (*sender)(event_message_name, message);
    }
}

static bool is_file_export(StringView method)
{
    return method == "docs:export"sv || method == "draw:export"sv;
}

static bool valid_export_format(StringView method, StringView format)
{
    if (method == "docs:export"sv)
        return format == "markdown"sv;
    return format == "png"sv || format == "svg"sv || format == "excalidraw"sv || format == "mermaid"sv;
}

bool refuse_private_notes_call(StringView name, JsonValue const& data, PageMessageSender const& send)
{
    if (name != "epoch:call"sv || !data.is_object())
        return false;
    auto const& request = data.as_object();
    auto method = request.get_string("method"sv).value_or(String {});
    String message;
    if (method.bytes_as_string_view().starts_with("docs:"sv))
        message = "Notes aren't available in private windows."_string;
    else if (method.bytes_as_string_view().starts_with("draw:"sv))
        message = "Drawings aren't available in private windows."_string;
    else
        return false;

    JsonObject result;
    result.set("ok"sv, false);
    result.set("message"sv, move(message));
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, true);
    reply.set("result"sv, move(result));
    send("epoch:reply"_string, JsonValue { move(reply) });
    return true;
}

void dispatch_reading_message(StringView name, JsonValue const& data, bool is_private, PageMessageSender const& send)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto method = request.get_string("method"sv).value_or(String {});
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, false);
    if (is_private) {
        reply.set("error"sv, "Reading list isn’t available in private windows."_string);
    } else if (method.is_one_of("reading:list"sv, "reading:get"sv, "reading:save"sv, "reading:mark"sv, "reading:unmark"sv, "reading:note"sv, "reading:position"sv, "reading:read"sv, "reading:remove"sv, "reading:preferences"sv)) {
        auto result = answer(method, request.get("data"sv).value_or(JsonValue {}));
        if (result.has_value()) {
            reply.set("ok"sv, true);
            reply.set("result"sv, result.release_value());
        }
    } else {
        reply.set("error"sv, "Unknown reading action"_string);
    }
    send("epoch:reply"_string, move(reply));
}

static bool restricted_method(StringView method)
{
    if (method == "draw:draft"sv)
        return true;
    if (method.starts_with("profiles:"sv) || method.starts_with("performance:"sv) || method.starts_with("peek:"sv) || method.starts_with("lab:"sv) || method.starts_with("recent:"sv) || method.starts_with("snooze:"sv))
        return true;
    if (method.starts_with("link:"sv) || method.starts_with("captions:"sv) || method.starts_with("ghost:"sv) || method.starts_with("paper:"sv) || method.starts_with("video:"sv) || method.starts_with("player:"sv) || method.starts_with("inspect:"sv) || method.starts_with("present:"sv))
        return true;
    return method.starts_with("reading:"sv) || method.starts_with("chat:"sv) || method.starts_with("bar:"sv) || method.starts_with("home:"sv)
        || method.starts_with("spaces:"sv) || method.starts_with("split:"sv) || method.starts_with("layout:"sv) || method.starts_with("dashboard:"sv)
        || method.starts_with("compare:"sv) || method.starts_with("visualizer:"sv) || method.starts_with("groups:"sv) || method.starts_with("sleep:"sv)
        || method.starts_with("research:"sv) || method.starts_with("trail:"sv) || method.starts_with("outline:"sv)
        || method.starts_with("highlights:"sv)
        || method.starts_with("recall:"sv) || method.starts_with("looks:"sv) || method.starts_with("tour:"sv)
        || method.starts_with("restyle:"sv) || method.starts_with("voice:"sv) || method.starts_with("passwords:"sv);
}

bool dispatch_page_message(StringView name, JsonValue const& data, PageMessageSender const& send, NotesExportPicker const& pick_export_path)
{
    if (name == "epoch:call"sv) {
        JsonObject reply;
        if (!data.is_object()) {
            reply.set("ok"sv, false);
            reply.set("error"sv, "Invalid bridge call"_string);
            send("epoch:reply"_string, JsonValue { move(reply) });
            return true;
        }

        auto const& obj = data.as_object();
        if (auto id = obj.get("id"sv); id.has_value())
            reply.set("id"sv, *id);

        auto method = obj.get_string("method"sv);
        if (!method.has_value() || method->is_empty()) {
            reply.set("ok"sv, false);
            reply.set("error"sv, "Missing method name"_string);
            send("epoch:reply"_string, JsonValue { move(reply) });
            return true;
        }

        auto payload = obj.get("data"sv).value_or(JsonValue {});
        if (restricted_method(*method)) {
            reply.set("ok"sv, false);
            reply.set("error"sv, "This action is unavailable on this page"_string);
        } else if (is_file_export(*method)) {
            JsonObject result;
            if (!pick_export_path || !payload.is_object() || !valid_export_format(*method, payload.as_object().get_string("format"sv).value_or(String {}))) {
                result.set("ok"sv, false);
                result.set("message"sv, "Export unavailable"_string);
                reply.set("result"sv, move(result));
            } else if (auto destination = pick_export_path(payload.as_object().get_bool("folder"sv).value_or(false)); destination.has_value()) {
                auto fields = payload.as_object();
                fields.set("destination"sv, destination.release_value());
                reply.set("result"sv, answer(*method, JsonValue { move(fields) }).value_or(JsonValue {}));
            } else {
                result.set("ok"sv, true);
                reply.set("result"sv, move(result));
            }
            reply.set("ok"sv, true);
        } else if (auto result = answer(*method, payload); result.has_value()) {
            auto error = *method == "setEpochSettings"sv && result->is_object()
                ? result->as_object().get_string("error"sv)
                : Optional<String const&> {};
            reply.set("ok"sv, !error.has_value());
            if (error.has_value())
                reply.set("error"sv, *error);
            else
                reply.set("result"sv, result.release_value());
        } else {
            reply.set("ok"sv, false);
            reply.set("error"sv, MUST(String::formatted("Unknown method: {}", *method)));
        }

        send("epoch:reply"_string, JsonValue { move(reply) });
        return true;
    }

    if (is_file_export(name) || restricted_method(name))
        return false;
    auto result = answer(name, data);
    if (!result.has_value())
        return false;

    send(String::from_utf8_with_replacement_character(name.bytes()), result.release_value());
    return true;
}

}
