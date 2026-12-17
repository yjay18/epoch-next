/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/SpeechBridge.h>

namespace Epoch {

SpeechBridge::SpeechBridge(u64 owner, bool is_private, OwnPtr<Voice> voice, Function<bool()> activate, PageMessageSender send)
    : m_owner(owner)
    , m_private(is_private)
    , m_voice(move(voice))
    , m_activate(move(activate))
    , m_send(move(send))
{
    if (!m_private) {
        m_registration = register_page_sender([this](auto const& name, JsonValue const& data) {
            if (!data.is_object() || data.as_object().get_string("event"sv) != "reading:changed"sv)
                return;
            auto info = data.as_object().get_object("data"sv);
            if (!m_id.is_empty() && info.has_value() && info->get_string("removed"sv) == m_id) {
                cancel();
                JsonObject result;
                result.set("playing"sv, false);
                update(move(result));
            }
            m_send(name, data);
        });
    }
}

SpeechBridge::~SpeechBridge()
{
    if (m_registration)
        unregister_page_sender(m_registration);
    cancel();
}

JsonObject SpeechBridge::request(JsonObject data)
{
    data.set("owner"sv, m_owner);
    auto result = answer("reading:audio"sv, move(data));
    if (result.has_value() && result->is_object())
        return result->as_object();
    JsonObject error;
    error.set("ok"sv, false);
    error.set("message"sv, "Playback is unavailable."_string);
    return error;
}

void SpeechBridge::cancel()
{
    if (m_id.is_empty())
        return;
    m_id = {};
    m_token = {};
    m_voice->stop();
    JsonObject data;
    data.set("action"sv, "stop"_string);
    (void)request(move(data));
}

void SpeechBridge::finished(String const& token, bool success)
{
    if (m_token != token || token.is_empty())
        return;
    if (!success) {
        cancel();
        JsonObject state;
        state.set("message"sv, "The system voice stopped."_string);
        update(move(state));
        return;
    }
    JsonObject data;
    data.set("action"sv, "finish"_string);
    data.set("token"sv, token);
    update(request(move(data)));
}

void SpeechBridge::update(JsonObject state)
{
    m_token = {};
    if (m_voice)
        m_voice->stop();
    if (state.get_bool("playing"sv).value_or(false)) {
        m_id = state.get_string("id"sv).value();
        if (!state.get_bool("paused"sv).value_or(false)) {
            m_token = state.get_string("token"sv).value();
            if (!m_voice->speak(state.get_string("text"sv).value(), state.get_u32("rate"sv).value(), [this, token = m_token](bool success) { finished(token, success); })) {
                cancel();
                state.set("playing"sv, false);
                state.set("message"sv, "A system voice is unavailable."_string);
            }
        }
    } else {
        cancel();
    }
    state.remove("text"sv);
    state.remove("token"sv);
    JsonObject event;
    event.set("event"sv, "reading:voice"_string);
    event.set("data"sv, move(state));
    m_send("epoch:event"_string, move(event));
}

void SpeechBridge::receive(StringView name, JsonValue const& data)
{
    if (m_private || name != "epoch:call"sv || !data.is_object() || data.as_object().get_string("method"sv) != "reading:player"sv)
        return dispatch_reading_message(name, data, m_private, m_send);

    auto payload = data.as_object().get_object("data"sv).value_or(JsonObject {});
    auto action = payload.get_string("action"sv).value_or(String {});
    JsonObject reply;
    reply.set("id"sv, data.as_object().get("id"sv).value_or(JsonValue {}));
    auto reject = [&](String error) {
        reply.set("ok"sv, false);
        reply.set("error"sv, move(error));
        m_send("epoch:reply"_string, move(reply));
    };
    if (!action.is_one_of("support"sv, "play"sv, "queue"sv, "redeem"sv, "pause"sv, "resume"sv, "rate"sv, "previous"sv, "next"sv, "skip"sv, "stop"sv))
        return reject("Unknown playback action."_string);

    if (action != "support"sv) {
        if (!m_voice)
            return reject("Speech is unavailable on this device."_string);
        if (!action.is_one_of("redeem"sv, "stop"sv) && !m_activate())
            return reject("Use a playback control in Reader."_string);
        auto state = request(move(payload));
        if (!state.get_bool("ok"sv).value_or(false))
            return reject(state.get_string("message"sv).value_or("Playback failed."_string));
        update(move(state));
    }
    JsonObject result;
    result.set("ok"sv, true);
    result.set("available"sv, !!m_voice);
    reply.set("ok"sv, true);
    reply.set("result"sv, move(result));
    m_send("epoch:reply"_string, move(reply));
}

}
