/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <Epoch/ChatBridge.h>
#include <Epoch/ChatPdf.h>

namespace Epoch {

static JsonValue call(StringView method, JsonValue const& data)
{
    auto result = answer(method, data);
    if (result.has_value() && result->is_object())
        return result.release_value();
    JsonObject failure;
    failure.set("ok"sv, false);
    failure.set("message"sv, "Chat is unavailable"_string);
    return failure;
}

namespace {

StringView secret_store_label()
{
#if defined(AK_OS_MACOS)
    return "Keychain"sv;
#else
    return "keyring"sv;
#endif
}

String memories_unavailable_message()
{
#if defined(AK_OS_MACOS)
    return "Couldn’t open Memories. Use a regular macOS profile with Keychain access."_string;
#else
    return "Couldn’t open Memories. Use a regular profile with keyring access."_string;
#endif
}

String missing_key_message()
{
#if defined(AK_OS_MACOS)
    return "Add this provider’s API key in Keychain first."_string;
#else
    return "Add this provider’s API key in your keyring first."_string;
#endif
}

}

ChatBridge::ChatBridge(bool is_private)
    : m_private(is_private)
{
    if (m_private)
        return;
    m_token = register_page_sender([this](String const& name, JsonValue const& data) {
        if (!data.is_object())
            return;
        auto event = data.as_object().get_string("event"sv).value_or(String {});
        if (!event.is_one_of("chat:enabled"sv, "chat:settings"sv, "chat:changed"sv, "chat:voiceAvailability"sv, "chat:voiceStopExternal"sv))
            return;
        if (event == "chat:voiceStopExternal"sv) {
            cancel_voice();
            return;
        }
        if (event == "chat:enabled"sv && !data.as_object().get_object("data"sv).value_or(JsonObject {}).get_bool("enabled"sv).value_or(false)) {
            cancel();
            cancel_voice();
            stop_speaking();
            m_voice_auto_send = {};
            cancel_key_dialog();
            m_key_saved_provider = {};
        }
        send(name, data);
    });
}

ChatBridge::~ChatBridge()
{
    // The page side of this object is already gone, so send no events. Destroying the
    // recogniser and the voice releases the microphone and stops speech.
    *m_alive = false;
    m_reading_key = false;
    ++m_key_generation;
    m_voice_listening = false;
    m_speaking = false;
    ++m_voice_generation;
    ++m_speak_generation;
    m_recogniser.clear();
    m_voice.clear();
    if (m_token)
        unregister_page_sender(m_token);
    if (m_has_local_data) {
        JsonObject editor;
        editor.set("owner"sv, m_token);
        (void)answer("chat:release"sv, move(editor));
    }
}

void ChatBridge::enrich_voice_availability(JsonValue& value) const
{
    if (!value.is_object())
        return;
    auto& obj = value.as_object();
    if (obj.get_bool("enabled"sv) != true)
        return;
    obj.set("voiceAvailable"sv, voice_available());
    obj.set("speechAvailable"sv, speech_available());
}

void ChatBridge::reply(JsonValue id, JsonValue result)
{
    JsonObject reply;
    reply.set("id"sv, move(id));
    reply.set("ok"sv, true);
    reply.set("result"sv, move(result));
    send("epoch:reply"_string, move(reply));
}

void ChatBridge::reject(JsonValue id, String error)
{
    JsonObject reply;
    reply.set("id"sv, move(id));
    reply.set("ok"sv, false);
    reply.set("error"sv, move(error));
    send("epoch:reply"_string, move(reply));
}

void ChatBridge::event(String name, JsonValue data)
{
    JsonObject message;
    message.set("event"sv, move(name));
    message.set("data"sv, move(data));
    send("epoch:event"_string, move(message));
}

void ChatBridge::receive(StringView name, JsonValue const& data)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto id = request.get("id"sv).value_or(JsonValue {});
    if (m_private) {
        reject(id, "Chat isn’t available in private windows."_string);
        return;
    }
    auto method = request.get_string("method"sv).value_or(String {});
    auto payload = request.get("data"sv).value_or(JsonValue {});
    // Both the editor and local attachments belong to this document.
    // Overwrite any owner supplied by the renderer.
    if (payload.is_object())
        payload.as_object().set("owner"sv, m_token);
    if (method == "chat:memoryClose"sv && payload.is_object()) {
        reply(id, call(method, payload));
        return;
    }
    if (method == "chat:state"sv) {
        auto result = call(method, payload);
        enrich_voice_availability(result);
        reply(id, move(result));
        return;
    }
    if (method.is_one_of("chat:list"sv, "chat:get"sv, "chat:inspect"sv, "chat:discard"sv, "chat:takeDraft"sv, "chat:image"sv)) {
        reply(id, call(method, payload));
        return;
    }
    if (method == "chat:voiceStop"sv) {
        finish_voice();
        JsonObject result;
        result.set("ok"sv, true);
        reply(id, move(result));
        return;
    }
    if (method == "chat:voiceCancel"sv) {
        cancel_voice();
        JsonObject result;
        result.set("ok"sv, true);
        reply(id, move(result));
        return;
    }
    if (method == "chat:stop"sv) {
        stop_speaking();
        cancel_voice();
        auto stopped = cancel();
        if (stopped.is_object() && stopped.as_object().get_bool("ok"sv).value_or(false)) {
            reply(id, move(stopped));
        } else {
            JsonObject result;
            result.set("ok"sv, true);
            reply(id, move(result));
        }
        return;
    }
    if (method == "chat:refresh"sv) {
        if (!payload.is_object()) {
            reject(id, "Invalid chat request"_string);
            return;
        }
        start(id, method, payload);
        return;
    }
    if (!method.is_one_of("chat:send"sv, "chat:generateImage"sv, "chat:saveImage"sv, "chat:copyImage"sv, "chat:saveKey"sv, "chat:removeKey"sv, "chat:configure"sv,
            "chat:enable"sv, "chat:remove"sv, "chat:note"sv, "chat:approve"sv, "chat:chooseFile"sv, "chat:chooseSources"sv,
            "chat:cardAnswer"sv, "chat:keepNote"sv, "chat:undoNote"sv, "chat:keepBoard"sv, "chat:undoBoard"sv, "chat:keepRestyle"sv, "chat:undoRestyle"sv,
            "chat:memoryUnlock"sv, "chat:memorySave"sv, "chat:memoryRemove"sv, "chat:memoryClear"sv, "chat:memoryUse"sv,
            "chat:voiceStart"sv)) {
        reject(id, "Unknown chat action"_string);
        return;
    }
    bool auto_save = false;
    if (method == "chat:configure"sv && payload.is_object() && !m_key_saved_provider.is_empty()
        && payload.as_object().get_string("provider"sv) == m_key_saved_provider) {
        auto current = call("chat:state"sv, {});
        auto const& fields = current.as_object();
        auto model = fields.get_string("model"sv);
        if (fields.get_bool("enabled"sv).value_or(false) && (!model.has_value() || model->is_empty()))
            auto_save = true;
    }
    bool voice_auto = false;
    if (method == "chat:send"sv && payload.is_object() && !m_voice_auto_send.is_empty()
        && payload.as_object().get_string("question"sv) == m_voice_auto_send) {
        voice_auto = true;
    }
    m_voice_auto_send = {};
    if (!payload.is_object() || (!auto_save && !voice_auto && !take_activation())) {
        reject(id, "Use the button in Chat to continue."_string);
        return;
    }
    if (method == "chat:voiceStart"sv) {
        auto status = call("chat:enabled"sv, {});
        if (!status.as_object().get_bool("enabled"sv).value_or(false) || m_turn_active || !m_stream.is_empty()) {
            reject(id, "Open an idle chat first."_string);
            return;
        }
        if (!voice_available()) {
            reject(id, "Voice input is unavailable."_string);
            return;
        }
        stop_speaking();
        cancel_voice();
        on_voice_session_starting();
        auto recogniser = make_recogniser();
        if (!recogniser || recogniser->availability() != VoiceAvailability::Available) {
            reject(id, "Voice input is unavailable."_string);
            return;
        }
        m_voice_draft = payload.as_object().get_string("draft"sv).value_or(String {});
        m_recogniser = move(recogniser);
        m_voice_listening = true;
        m_voice_transcript = {};
        u64 gen = ++m_voice_generation;
        JsonObject ok;
        ok.set("ok"sv, true);
        reply(id, move(ok));
        m_recogniser->start({
            .on_partial = [this, gen](String const& partial) {
                if (!m_voice_listening || m_voice_generation != gen)
                    return;
                m_voice_transcript = partial;
                start_voice_silence_timer(2000, [this, gen] {
                    if (m_voice_listening && m_voice_generation == gen)
                        finish_voice();
                });
                event("chat:voicePartial"_string, JsonValue(partial));
            },
            .on_final = [this, gen](String const& final_text) {
                if (!m_voice_listening || m_voice_generation != gen)
                    return;
                m_voice_transcript = final_text;
                finish_voice();
            },
            .on_error = [this, gen](bool denied) {
                if (!m_voice_listening || m_voice_generation != gen)
                    return;
                m_voice_listening = false;
                ++m_voice_generation;
                stop_voice_silence_timer();
                if (m_recogniser) {
                    m_recogniser->stop();
                    m_recogniser.clear();
                }
                m_voice_transcript = {};
                m_voice_draft = {};
                if (denied) {
                    JsonObject avail;
                    avail.set("voiceAvailable"sv, false);
                    avail.set("speechAvailable"sv, speech_available());
                    event("chat:voiceAvailability"_string, move(avail));
                }
                JsonObject done;
                done.set("cancelled"sv, true);
                done.set("denied"sv, denied);
                event("chat:voiceDone"_string, move(done));
            },
            .on_ready = [this, gen] {
                if (!m_voice_listening || m_voice_generation != gen)
                    return;
                start_voice_silence_timer(2000, [this, gen] {
                    if (m_voice_listening && m_voice_generation == gen)
                        finish_voice();
                });
            },
        });
        return;
    }
    if (method == "chat:configure"sv
        || (method == "chat:enable"sv && !payload.as_object().get_bool("enabled"sv).value_or(true)))
        m_key_saved_provider = {};
    if (method.is_one_of("chat:chooseFile"sv, "chat:chooseSources"sv)) {
        auto status = call("chat:enabled"sv, {});
        if (!status.as_object().get_bool("enabled"sv).value_or(false) || !m_stream.is_empty()) {
            reject(id, "Open an idle chat first."_string);
            return;
        }
        // Never accept a path, document, tab or source text from the renderer.
        if (method == "chat:chooseSources"sv) {
            m_has_local_data = true;
            choose_sources(move(id), m_token);
        } else {
            choose_file(move(id));
        }
        return;
    }
    if (method == "chat:memoryUnlock"sv) {
        if (!secret_store_available()) {
            reject(id, "Couldn’t open Memories. System keyring is unavailable."_string);
            return;
        }
        auto status = call("chat:memorySlot"sv, payload);
        auto const& entry = status.as_object();
        if (!entry.get_bool("ok"sv).value_or(false)) {
            reply(id, move(status));
            return;
        }
        auto slot = entry.get_string("slot"sv);
        if (!slot.has_value()) {
            reject(id, memories_unavailable_message());
            return;
        }
        bool create = entry.get_bool("create"sv).value_or(false);
        unlock_memories_async(*slot, create, m_token, [this, alive = m_alive, id, payload](bool unlocked) {
            if (!*alive)
                return;
            if (!unlocked) {
                reject(id, memories_unavailable_message());
                return;
            }
            m_has_local_data = true;
            reply(id, call("chat:memoryList"sv, payload));
        });
        return;
    }
    if (method == "chat:saveImage"sv) {
        auto status = call("chat:enabled"sv, {});
        if (!status.as_object().get_bool("enabled"sv).value_or(false)) {
            reject(id, "Turn on chat first"_string);
            return;
        }
        auto check = call("chat:imageCheck"sv, payload);
        auto const& fields = check.as_object();
        if (!fields.get_bool("ok"sv).value_or(false)) {
            reply(id, move(check));
            return;
        }
        auto name = fields.get_string("name"sv);
        auto ext = fields.get_string("ext"sv);
        if (!name.has_value() || !ext.has_value()) {
            reject(id, "Image no longer saved"_string);
            return;
        }
        choose_save_image(move(id), *name, *ext);
        return;
    }
    if (method == "chat:copyImage"sv) {
        auto status = call("chat:enabled"sv, {});
        if (!status.as_object().get_bool("enabled"sv).value_or(false)) {
            reject(id, "Turn on chat first"_string);
            return;
        }
        auto result = call("chat:image"sv, payload);
        auto const& fields = result.as_object();
        if (!fields.get_bool("ok"sv).value_or(false)) {
            reply(id, move(result));
            return;
        }
        auto mime = fields.get_string("mime"sv).value_or(String {});
        auto b64 = fields.get_string("data"sv).value_or(String {});
        auto decoded = decode_base64(b64.bytes_as_string_view());
        if (decoded.is_error() || !copy_image(mime, decoded.value().bytes())) {
            reject(id, "Couldn’t copy this image."_string);
            return;
        }
        JsonObject ok;
        ok.set("ok"sv, true);
        reply(id, move(ok));
        return;
    }
    if (method == "chat:cardAnswer"sv) {
        if (!m_turn_active) {
            reject(id, "No question is waiting."_string);
            return;
        }
        auto result = call(method, payload);
        if (!result.as_object().get_bool("ok"sv).value_or(false)) {
            reply(id, move(result));
            return;
        }
        JsonObject ok;
        ok.set("ok"sv, true);
        reply(id, move(ok));
        handle_tool_step(move(result));
        return;
    }
    if (method.is_one_of("chat:send"sv, "chat:generateImage"sv, "chat:saveKey"sv, "chat:removeKey"sv)) {
        if (method == "chat:send"sv) {
            stop_speaking();
            cancel_voice();
        }
        start(id, method, payload);
        return;
    }
    if (method.is_one_of("chat:keepRestyle"sv, "chat:undoRestyle"sv, "chat:keepBoard"sv, "chat:undoBoard"sv)) {
        auto obj = payload.as_object();
        obj.set("_private"sv, m_private);
        obj.set("_temporary"sv, is_temporary_profile());
        reply(id, call(method, JsonValue(move(obj))));
        return;
    }
    auto res = call(method, payload);
    if (method.is_one_of("chat:configure"sv, "chat:enable"sv)) {
        enrich_voice_availability(res);
        if (method == "chat:configure"sv && payload.as_object().get_bool("speakReplies"sv) == false)
            stop_speaking();
        if (method == "chat:enable"sv && payload.as_object().get_bool("enabled"sv) == false) {
            cancel_voice();
            stop_speaking();
        }
    }
    reply(id, move(res));
}

void ChatBridge::sources_chosen(JsonValue id, JsonObject result)
{
    if (m_private || result.is_empty()) {
        result = {};
        result.set("ok"sv, true);
        result.set("cancelled"sv, true);
    }
    reply(move(id), move(result));
}

void ChatBridge::file_chosen(JsonValue id, String path)
{
    if (path.is_empty() || m_private) {
        JsonObject cancelled;
        cancelled.set("ok"sv, true);
        cancelled.set("cancelled"sv, true);
        reply(move(id), move(cancelled));
        return;
    }
    m_has_local_data = true;
    JsonObject input;
    input.set("owner"sv, m_token);
    if (path.ends_with_bytes(".pdf"sv, CaseSensitivity::CaseInsensitive)) {
        auto extracted = extract_pdf_text(path, 24 * 1024);
        if (!extracted.has_value()) {
            JsonObject failure;
            failure.set("ok"sv, false);
            failure.set("message"sv, "Couldn’t read text from this PDF."_string);
            reply(move(id), move(failure));
            return;
        }
        input.set("pdfText"sv, move(extracted->text));
        input.set("pdfShownPages"sv, extracted->shown_pages);
        input.set("pdfTotalPages"sv, extracted->total_pages);
        input.set("pdfTruncated"sv, extracted->truncated);
    }
    input.set("path"sv, move(path));
    reply(move(id), call("chat:file"sv, move(input)));
}

void ChatBridge::image_save_chosen(JsonValue id, String name, String path)
{
    if (path.is_empty() || m_private) {
        JsonObject cancelled;
        cancelled.set("ok"sv, true);
        cancelled.set("cancelled"sv, true);
        reply(move(id), move(cancelled));
        return;
    }
    JsonObject input;
    input.set("name"sv, move(name));
    input.set("path"sv, move(path));
    reply(move(id), call("chat:exportImage"sv, move(input)));
}

void ChatBridge::start(JsonValue id, StringView method, JsonValue const& data)
{
    if (!m_stream.is_empty() || m_turn_active || m_reading_key) {
        reject(id, "Another request is running"_string);
        return;
    }
    auto slot = call("chat:slot"sv, data);
    auto const& fields = slot.as_object();
    if (!fields.get_bool("ok"sv).value_or(false)) {
        reply(id, move(slot));
        return;
    }
    auto local = fields.get_bool("local"sv).value_or(false);
    auto preset = fields.get_string("provider"sv).value_or(String {});
    auto account = fields.get_string("account"sv).value_or(String {});
    if (method.is_one_of("chat:saveKey"sv, "chat:removeKey"sv)) {
        if (local) {
            reject(id, "Ollama doesn’t need a key"_string);
            return;
        }
        edit_key(id, preset, fields.get_string("label"sv).value_or(String {}), account, method == "chat:removeKey"sv);
        return;
    }

    auto question = method == "chat:send"sv && data.is_object() ? data.as_object().get_string("question"sv) : Optional<String> {};
    bool restyle_off = question.has_value()
        && question->bytes_as_string_view().trim_whitespace().equals_ignoring_ascii_case("/restyle off"sv);
    auto kind = method == "chat:refresh"sv ? "models"_string
        : method == "chat:generateImage"sv ? "images"_string
        : "chat"_string;
    auto rust_method = method == "chat:refresh"sv ? "chat:models"sv
        : method == "chat:generateImage"sv ? "chat:beginImage"sv
        : "chat:begin"sv;
    JsonValue outgoing_payload = data;
    if (method == "chat:send"sv && outgoing_payload.is_object()) {
        auto obj = outgoing_payload.as_object();
        obj.set("_private"sv, m_private);
        obj.set("_temporary"sv, is_temporary_profile());
        obj.set("_notesAccess"sv, !m_private && notes_surface_active());
        obj.remove("_frontBoard"sv);
        if (!m_private && !is_temporary_profile()) {
            if (auto board = resolve_front_board(); board.has_value() && !board->is_empty())
                obj.set("_frontBoard"sv, *board);
        }
        obj.remove("_targetTab"sv);
        if (auto target = resolve_read_page_target(); target.has_value())
            obj.set("_targetTab"sv, JsonValue(*target));
        outgoing_payload = JsonValue(move(obj));
    }

    if (local || restyle_off) {
        begin_with_key(move(id), move(preset), move(account), local, move(kind), rust_method, move(outgoing_payload), {});
        return;
    }

    m_reading_key = true;
    u64 key_gen = ++m_key_generation;
    m_key_reply_id = id;
    auto key_account = account;
    read_key(key_account, [this, alive = m_alive, key_gen, id = move(id), preset = move(preset), account = move(account), local, kind = move(kind), rust_method, outgoing_payload = move(outgoing_payload)](Optional<ByteString> secret) mutable {
        if (!*alive || !m_reading_key || key_gen != m_key_generation)
            return;
        m_reading_key = false;
        m_key_reply_id = JsonValue {};
        if (!secret.has_value() || secret->is_empty()) {
            reject(move(id), missing_key_message());
            return;
        }
        begin_with_key(move(id), move(preset), move(account), local, move(kind), rust_method, move(outgoing_payload), secret.release_value());
    });
}

void ChatBridge::begin_with_key(JsonValue id, String preset, String account, bool local, String kind, StringView rust_method, JsonValue outgoing_payload, ByteString key)
{
    auto outgoing = call(rust_method, outgoing_payload);
    auto const& job = outgoing.as_object();
    if (!job.get_bool("ok"sv).value_or(false)) {
        reply(id, move(outgoing));
        return;
    }
    auto cont = job.get_string("continue"sv).value_or(String {});
    if (cont == "done"sv) {
        reply(id, move(outgoing));
        return;
    }
    if (cont.is_one_of("card"sv, "action"sv)) {
        m_pending_id = job.get_string("request"sv).value_or(String {});
        m_turn_active = true;
        m_active_provider = preset;
        m_active_account = account;
        m_active_local = local;
        JsonObject result;
        result.set("ok"sv, true);
        reply(id, move(result));
        handle_tool_step(move(outgoing));
        return;
    }
    m_stream = job.get_string("request"sv).value();
    m_pending_id = m_stream;
    m_turn_active = (rust_method == "chat:begin"sv);
    m_active_provider = preset;
    m_active_account = account;
    m_active_local = local;
    m_active_session_id = {};
    if (auto sid = job.get_string("sessionId"sv); sid.has_value())
        m_active_session_id = sid->to_byte_string();
    JsonObject result;
    result.set("ok"sv, true);
    reply(id, move(result));
    request(move(preset), move(kind), move(key), job.get_string("body"sv)->to_byte_string(), m_active_session_id);
}

void ChatBridge::key_edited(JsonValue id, String preset, bool remove, bool success)
{
    if (!success) {
        reject(id, MUST(String::formatted("Couldn’t update the key in {}.", secret_store_label())));
        return;
    }
    if (remove) {
        if (m_key_saved_provider == preset)
            m_key_saved_provider = {};
    } else {
        m_key_saved_provider = preset;
    }
    JsonObject payload;
    payload.set("provider"sv, move(preset));
    payload.set("hasKey"sv, !remove);
    reply(id, call("chat:keyChanged"sv, move(payload)));
}

void ChatBridge::receive_bytes(ReadonlyBytes bytes)
{
    if (m_stream.is_empty() || bytes.is_empty())
        return;
    while (!m_stream.is_empty() && !bytes.is_empty()) {
        auto part = bytes.trim(64 * KiB);
        bytes = bytes.slice(part.size());
        JsonObject payload;
        payload.set("request"sv, m_stream);
        payload.set("bytes"sv, MUST(encode_base64(part)));
        auto response = call("chat:chunk"sv, move(payload));
        if (!response.as_object().get_bool("ok"sv).value_or(false)) {
            cancel();
            event("chat:finished"_string, move(response));
            return;
        }
        if (auto delta = response.as_object().get_string("delta"sv); delta.has_value() && !delta->is_empty())
            event("chat:delta"_string, *delta);
    }
}

void ChatBridge::finish(bool error, Optional<u32> status, ByteString error_body)
{
    if (m_stream.is_empty())
        return;
    JsonObject payload;
    payload.set("request"sv, exchange(m_stream, {}));
    payload.set("failed"sv, error);
    payload.set("status"sv, status.value_or(0));
    if (!error_body.is_empty() && error_body.length() <= 4096)
        payload.set("errorBody"sv, String::from_utf8_with_replacement_character(error_body.bytes()));
    handle_tool_step(call("chat:finish"sv, move(payload)));
}

void ChatBridge::tool_action_done(String step, JsonObject result)
{
    if (!m_turn_active)
        return;
    result.set("owner"sv, m_token);
    result.set("step"sv, move(step));
    handle_tool_step(call("chat:toolDone"sv, move(result)));
}

void ChatBridge::handle_tool_step(JsonValue result)
{
    auto const& obj = result.as_object();
    if (!obj.get_bool("ok"sv).value_or(false)) {
        m_turn_active = false;
        m_pending_id = {};
        m_active_session_id = {};
        cancel_tool_action();
        release_agent();
        event("chat:finished"_string, move(result));
        return;
    }
    auto cont = obj.get_string("continue"sv).value_or(String {});
    if (cont == "card"sv) {
        if (auto req = obj.get_string("request"sv); req.has_value())
            m_pending_id = *req;
        event("chat:card"_string, obj.get("card"sv).value_or(JsonValue {}));
        return;
    }
    if (cont == "action"sv) {
        if (auto req = obj.get_string("request"sv); req.has_value())
            m_pending_id = *req;
        run_tool_action(obj.get_object("action"sv).value_or(JsonObject {}));
        return;
    }
    if (cont == "request"sv) {
        if (obj.get_bool("separator"sv).value_or(false))
            event("chat:delta"_string, "\n\n"_string);
        auto next_stream = obj.get_string("request"sv).value();
        auto body_bytes = obj.get_string("body"sv)->to_byte_string();
        if (auto sid = obj.get_string("sessionId"sv); sid.has_value())
            m_active_session_id = sid->to_byte_string();
        if (m_active_local) {
            m_stream = move(next_stream);
            m_pending_id = m_stream;
            request(m_active_provider, "chat"_string, {}, move(body_bytes), m_active_session_id);
            return;
        }
        m_reading_key = true;
        u64 key_gen = ++m_key_generation;
        m_key_reply_id = JsonValue {};
        read_key(m_active_account, [this, alive = m_alive, key_gen, next_stream = move(next_stream), body_bytes = move(body_bytes)](Optional<ByteString> secret) mutable {
            if (!*alive || !m_reading_key || key_gen != m_key_generation)
                return;
            m_reading_key = false;
            if (!secret.has_value() || secret->is_empty()) {
                cancel();
                JsonObject err;
                err.set("ok"sv, false);
                err.set("message"sv, missing_key_message());
                event("chat:finished"_string, move(err));
                return;
            }
            m_stream = move(next_stream);
            m_pending_id = m_stream;
            request(m_active_provider, "chat"_string, secret.release_value(), move(body_bytes), m_active_session_id);
        });
        return;
    }
    Vector<String> parts;
    auto final_result = result.as_object();
    if (auto raw_parts = final_result.get_array("_speechParts"sv); raw_parts.has_value()) {
        for (auto const& item : raw_parts->values()) {
            if (item.is_string() && !item.as_string().is_empty())
                parts.append(item.as_string());
        }
        final_result.remove("_speechParts"sv);
    }
    if (final_result.get_bool("releaseAgent"sv).value_or(false))
        release_agent();
    m_turn_active = false;
    m_pending_id = {};
    m_active_session_id = {};
    event("chat:finished"_string, JsonValue(move(final_result)));
    if (!parts.is_empty())
        speak_parts(move(parts));
}

void ChatBridge::finish_voice()
{
    if (!m_voice_listening)
        return;
    m_voice_listening = false;
    ++m_voice_generation;
    stop_voice_silence_timer();
    if (m_recogniser) {
        m_recogniser->stop();
        m_recogniser.clear();
    }
    auto transcript = exchange(m_voice_transcript, {});
    auto draft = exchange(m_voice_draft, {});

    JsonObject query;
    query.set("text"sv, move(transcript));
    query.set("draft"sv, move(draft));
    auto prepared = call("voice:prepareQuestion"sv, move(query));
    auto const& fields = prepared.as_object();
    bool empty = fields.get_bool("empty"sv).value_or(true);
    auto text = fields.get_string("text"sv).value_or(String {});
    bool auto_send = fields.get_bool("autoSend"sv).value_or(false);
    if (auto_send && !empty && !text.is_empty())
        m_voice_auto_send = text;
    JsonObject done;
    done.set("cancelled"sv, false);
    done.set("empty"sv, empty);
    done.set("text"sv, move(text));
    done.set("autoSend"sv, auto_send);
    event("chat:voiceDone"_string, move(done));
}

void ChatBridge::cancel_voice()
{
    bool was_listening = m_voice_listening;
    m_voice_listening = false;
    ++m_voice_generation;
    stop_voice_silence_timer();
    if (m_recogniser) {
        m_recogniser->stop();
        m_recogniser.clear();
    }
    m_voice_transcript = {};
    m_voice_draft = {};
    if (was_listening) {
        JsonObject done;
        done.set("cancelled"sv, true);
        event("chat:voiceDone"_string, move(done));
    }
}

void ChatBridge::speak_parts(Vector<String> parts)
{
    stop_speaking();
    if (parts.is_empty() || !speech_available())
        return;
    if (!m_voice)
        m_voice = make_voice();
    if (!m_voice)
        return;
    m_speaking = true;
    u64 gen = ++m_speak_generation;
    m_speech_queue = move(parts);
    m_speech_index = 0;
    JsonObject started;
    started.set("speaking"sv, true);
    event("chat:speaking"_string, move(started));
    speak_next_part(gen);
}

void ChatBridge::speak_next_part(u64 gen)
{
    if (!m_speaking || gen != m_speak_generation || !m_voice || m_speech_index >= m_speech_queue.size()) {
        stop_speaking();
        return;
    }
    auto text = m_speech_queue[m_speech_index++];
    if (!m_voice->speak(text, 100, [this, gen](bool ok) {
            if (!m_speaking || gen != m_speak_generation)
                return;
            if (!ok || m_speech_index >= m_speech_queue.size()) {
                stop_speaking();
                return;
            }
            speak_next_part(gen);
        })) {
        stop_speaking();
    }
}

void ChatBridge::stop_speaking()
{
    bool was_speaking = m_speaking;
    m_speaking = false;
    ++m_speak_generation;
    m_speech_queue.clear();
    m_speech_index = 0;
    if (m_voice)
        m_voice->stop();
    if (was_speaking) {
        JsonObject stopped;
        stopped.set("speaking"sv, false);
        event("chat:speaking"_string, move(stopped));
    }
}

void ChatBridge::notify_agent_tab_event(u64 view, String kind, String url, String title)
{
    if (!m_turn_active)
        return;
    bool is_takeover = kind == "takeover"sv;
    JsonObject payload;
    payload.set("view"sv, view);
    payload.set("kind"sv, move(kind));
    if (!url.is_empty())
        payload.set("url"sv, move(url));
    if (!title.is_empty())
        payload.set("title"sv, move(title));
    auto res = call("chat:agentTabEvent"sv, move(payload));
    if (auto rel = res.as_object().get_array("release"sv); rel.has_value()) {
        Vector<u64> views;
        for (auto const& item : rel->values()) {
            if (auto v = item.get_u64(); v.has_value())
                views.append(*v);
        }
        if (!views.is_empty())
            release_agent_views(views);
    }
    if (is_takeover)
        pause_agent("Owner takeover"sv);
}

void ChatBridge::pause_agent(StringView reason)
{
    if (!m_turn_active)
        return;
    if (m_reading_key) {
        m_reading_key = false;
        ++m_key_generation;
        if (!m_key_reply_id.is_null())
            reject(exchange(m_key_reply_id, JsonValue {}), "Stopped"_string);
    }
    cancel_request();
    cancel_tool_action();
    m_stream = {};
    JsonObject payload;
    payload.set("reason"sv, MUST(String::from_utf8(reason)));
    auto res = call("chat:agentPause"sv, move(payload));
    auto const& obj = res.as_object();
    if (!obj.get_bool("paused"sv).value_or(false))
        return;
    release_agent();
    event("chat:card"_string, obj.get("card"sv).value_or(JsonValue {}));
}

JsonValue ChatBridge::cancel()
{
    if (m_stream.is_empty() && !m_turn_active && !m_reading_key)
        return {};
    if (m_reading_key) {
        m_reading_key = false;
        ++m_key_generation;
        if (!m_key_reply_id.is_null())
            reject(exchange(m_key_reply_id, JsonValue {}), "Stopped"_string);
    }
    cancel_request();
    cancel_tool_action();
    release_agent();
    m_stream = {};
    m_turn_active = false;
    m_active_session_id = {};
    auto req = exchange(m_pending_id, {});
    if (!req.is_empty()) {
        JsonObject payload;
        payload.set("request"sv, move(req));
        if (auto res = answer("chat:stop"sv, move(payload)); res.has_value())
            return res.release_value();
    }
    return {};
}

}
