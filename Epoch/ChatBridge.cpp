/*
 * Copyright (c) 2026-present, the Epoch Next developers.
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

ChatBridge::ChatBridge(bool is_private)
    : m_private(is_private)
{
    if (m_private)
        return;
    m_token = register_page_sender([this](String const& name, JsonValue const& data) {
        if (!data.is_object())
            return;
        auto event = data.as_object().get_string("event"sv).value_or(String {});
        if (!event.is_one_of("chat:enabled"sv, "chat:settings"sv, "chat:changed"sv))
            return;
        if (event == "chat:enabled"sv && !data.as_object().get_object("data"sv).value_or(JsonObject {}).get_bool("enabled"sv).value_or(false)) {
            cancel();
            cancel_key_dialog();
            m_key_saved_provider = {};
        }
        send(name, data);
    });
}

ChatBridge::~ChatBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
    if (m_has_local_data) {
        JsonObject editor;
        editor.set("owner"sv, m_token);
        (void)answer("chat:release"sv, move(editor));
    }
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
    if (method.is_one_of("chat:state"sv, "chat:list"sv, "chat:get"sv, "chat:inspect"sv, "chat:discard"sv, "chat:takeDraft"sv, "chat:image"sv)) {
        reply(id, call(method, payload));
        return;
    }
    if (method == "chat:stop"sv) {
        cancel();
        JsonObject result;
        result.set("ok"sv, true);
        reply(id, move(result));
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
            "chat:cardAnswer"sv, "chat:keepNote"sv, "chat:undoNote"sv, "chat:keepRestyle"sv, "chat:undoRestyle"sv,
            "chat:memoryUnlock"sv, "chat:memorySave"sv, "chat:memoryRemove"sv, "chat:memoryClear"sv, "chat:memoryUse"sv)) {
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
    if (!payload.is_object() || (!auto_save && !take_activation())) {
        reject(id, "Use the button in Chat to continue."_string);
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
        auto status = call("chat:memorySlot"sv, payload);
        auto const& entry = status.as_object();
        if (!entry.get_bool("ok"sv).value_or(false)) {
            reply(id, move(status));
            return;
        }
        auto slot = entry.get_string("slot"sv);
        if (!slot.has_value() || !unlock_memories(*slot, entry.get_bool("create"sv).value_or(false), m_token)) {
            reject(id, "Couldn’t open Memories. Use a regular macOS profile with Keychain access."_string);
            return;
        }
        m_has_local_data = true;
        reply(id, call("chat:memoryList"sv, payload));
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
        start(id, method, payload);
        return;
    }
    if (method.is_one_of("chat:keepRestyle"sv, "chat:undoRestyle"sv)) {
        auto obj = payload.as_object();
        obj.set("_private"sv, m_private);
        obj.set("_temporary"sv, is_temporary_profile());
        reply(id, call(method, JsonValue(move(obj))));
        return;
    }
    reply(id, call(method, payload));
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
#ifdef AK_OS_MACOS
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
#else
        JsonObject failure;
        failure.set("ok"sv, false);
        failure.set("message"sv, "PDF attachments aren’t available on this platform."_string);
        reply(move(id), move(failure));
        return;
#endif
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
    if (!m_stream.is_empty() || m_turn_active) {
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
    ByteString key;
    if (!local && !restyle_off) {
        auto secret = key_for(account);
        if (!secret.has_value() || secret->is_empty()) {
            reject(id, "Add this provider’s API key in Keychain first."_string);
            return;
        }
        key = secret.release_value();
    }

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
        obj.remove("_targetTab"sv);
        if (auto target = resolve_read_page_target(); target.has_value())
            obj.set("_targetTab"sv, JsonValue(*target));
        outgoing_payload = JsonValue(move(obj));
    }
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
    m_turn_active = (method == "chat:send"sv);
    m_active_provider = preset;
    m_active_account = account;
    m_active_local = local;
    JsonObject result;
    result.set("ok"sv, true);
    reply(id, move(result));
    request(move(preset), move(kind), move(key), job.get_string("body"sv)->to_byte_string());
}

void ChatBridge::key_edited(JsonValue id, String preset, bool remove, bool success)
{
    if (!success) {
        reject(id, "Couldn’t update the key in Keychain."_string);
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
        ByteString key;
        if (!m_active_local) {
            auto secret = key_for(m_active_account);
            if (!secret.has_value() || secret->is_empty()) {
                cancel();
                JsonObject err;
                err.set("ok"sv, false);
                err.set("message"sv, "Add this provider’s API key in Keychain first."_string);
                event("chat:finished"_string, move(err));
                return;
            }
            key = secret.release_value();
        }
        m_stream = obj.get_string("request"sv).value();
        m_pending_id = m_stream;
        request(m_active_provider, "chat"_string, move(key), obj.get_string("body"sv)->to_byte_string());
        return;
    }
    if (obj.get_bool("releaseAgent"sv).value_or(false))
        release_agent();
    m_turn_active = false;
    m_pending_id = {};
    event("chat:finished"_string, move(result));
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

void ChatBridge::cancel()
{
    if (m_stream.is_empty() && !m_turn_active)
        return;
    cancel_request();
    cancel_tool_action();
    release_agent();
    m_stream = {};
    m_turn_active = false;
    auto req = exchange(m_pending_id, {});
    if (!req.is_empty()) {
        JsonObject payload;
        payload.set("request"sv, move(req));
        (void)answer("chat:stop"sv, move(payload));
    }
}

}
