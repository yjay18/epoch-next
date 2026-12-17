/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/LooksBridge.h>

namespace Epoch {

LooksBridge::LooksBridge(bool is_private, Function<bool()> activate, PageMessageSender send, Function<void()> refresh)
    : m_private(is_private)
    , m_activate(move(activate))
    , m_send(move(send))
    , m_refresh(move(refresh))
{
    if (!m_private) {
        m_token = register_page_sender([this](auto const& name, JsonValue const& data) {
            if (!m_writing && name == "epoch:event"sv && data.is_object() && data.as_object().get_string("event"sv) == "looks:changed"sv)
                m_send(name, data);
        });
    }
}

LooksBridge::~LooksBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
}

void LooksBridge::receive(StringView name, JsonValue const& data)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    auto reject = [&](String error) {
        reply.set("ok"sv, false);
        reply.set("error"sv, move(error));
        m_send("epoch:reply"_string, move(reply));
    };
    if (m_private)
        return reject("Choose a look in a regular window."_string);
    auto method = request.get_string("method"sv).value_or(String {});
    bool write = !method.is_one_of("looks:get"sv, "looks:preview"sv);
    if (write) {
        if (!method.is_one_of("looks:apply"sv, "looks:install"sv, "looks:remove"sv, "looks:reset"sv, "looks:undo"sv))
            return reject("Unknown appearance action."_string);
        if (!m_activate())
            return reject("Use a Looks control to continue."_string);
    }
    m_writing = write;
    auto result = answer(method, request.get_object("data"sv).value_or(JsonObject {}));
    m_writing = false;
    if (!result.has_value() || !result->is_object())
        return reject("Looks unavailable."_string);
    if (write && result->as_object().get_bool("ok"sv).value_or(false))
        m_refresh();
    reply.set("ok"sv, true);
    reply.set("result"sv, result.release_value());
    m_send("epoch:reply"_string, move(reply));
}

}
