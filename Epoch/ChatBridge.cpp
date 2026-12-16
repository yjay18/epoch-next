/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <AK/Base64.h>
#include <Epoch/ChatBridge.h>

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
    if (method.is_one_of("chat:state"sv, "chat:list"sv, "chat:get"sv, "chat:inspect"sv, "chat:discard"sv, "chat:takeDraft"sv)) {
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
    if (!method.is_one_of("chat:send"sv, "chat:saveKey"sv, "chat:removeKey"sv, "chat:configure"sv,
            "chat:enable"sv, "chat:remove"sv, "chat:note"sv, "chat:approve"sv, "chat:chooseFile"sv, "chat:chooseSources"sv,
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
    if (method.is_one_of("chat:send"sv, "chat:saveKey"sv, "chat:removeKey"sv)) {
        start(id, method, payload);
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
    input.set("path"sv, move(path));
    reply(move(id), call("chat:file"sv, move(input)));
}

void ChatBridge::start(JsonValue id, StringView method, JsonValue const& data)
{
    if (!m_stream.is_empty()) {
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

    ByteString key;
    if (!local) {
        auto secret = key_for(account);
        if (!secret.has_value() || secret->is_empty()) {
            reject(id, "Add this provider’s API key in Keychain first."_string);
            return;
        }
        key = secret.release_value();
    }

    auto models = method == "chat:refresh"sv;
    auto outgoing = call(models ? "chat:models"sv : "chat:begin"sv, data);
    auto const& job = outgoing.as_object();
    if (!job.get_bool("ok"sv).value_or(false)) {
        reply(id, move(outgoing));
        return;
    }
    m_stream = job.get_string("request"sv).value();
    JsonObject result;
    result.set("ok"sv, true);
    reply(id, move(result));
    request(move(preset), models, move(key), job.get_string("body"sv)->to_byte_string());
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
    JsonObject payload;
    payload.set("request"sv, m_stream);
    payload.set("bytes"sv, MUST(encode_base64(bytes)));
    auto response = call("chat:chunk"sv, move(payload));
    if (!response.as_object().get_bool("ok"sv).value_or(false)) {
        cancel();
        event("chat:finished"_string, move(response));
        return;
    }
    if (auto delta = response.as_object().get_string("delta"sv); delta.has_value() && !delta->is_empty())
        event("chat:delta"_string, *delta);
}

void ChatBridge::finish(bool error, Optional<u32> status)
{
    if (m_stream.is_empty())
        return;
    JsonObject payload;
    payload.set("request"sv, exchange(m_stream, {}));
    payload.set("failed"sv, error);
    payload.set("status"sv, status.value_or(0));
    event("chat:finished"_string, call("chat:finish"sv, move(payload)));
}

void ChatBridge::cancel()
{
    if (m_stream.is_empty())
        return;
    cancel_request();
    JsonObject payload;
    payload.set("request"sv, exchange(m_stream, {}));
    (void)answer("chat:stop"sv, move(payload));
}

}
