/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/SpacesBridge.h>

namespace Epoch {

SpacesBridge::SpacesBridge(bool is_private)
    : m_private(is_private)
{
    if (!m_private) {
        m_token = register_page_sender([this](auto const& name, JsonValue const& data) {
            if (data.is_object() && data.as_object().get_string("event"sv) == "spaces:changed"sv)
                send(name, data);
        });
    }
}

SpacesBridge::~SpacesBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
    discard();
}

void SpacesBridge::discard()
{
    if (m_draft.has_value()) {
        JsonObject payload;
        payload.set("draft"sv, m_draft.release_value());
        (void)answer("spaces:discard"sv, move(payload));
    }
}

void SpacesBridge::receive(StringView name, JsonValue const& message)
{
    if (name != "epoch:call"sv || !message.is_object())
        return;
    auto const& request = message.as_object();
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    auto reject = [&](String error) {
        reply.set("ok"sv, false);
        reply.set("error"sv, move(error));
        send("epoch:reply"_string, move(reply));
    };
    if (m_private)
        return reject("Spaces aren’t available in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    auto payload = request.get_object("data"sv).value_or(JsonObject {});
    if (method == "spaces:discard"sv) {
        if (m_draft.has_value() && payload.get_string("draft"sv) == m_draft)
            discard();
        JsonObject data;
        data.set("ok"sv, true);
        reply.set("ok"sv, true);
        reply.set("result"sv, move(data));
        send("epoch:reply"_string, move(reply));
        return;
    }
    if (!method.is_one_of("spaces:list"sv, "spaces:get"sv, "spaces:takeEditor"sv)) {
        if (!method.is_one_of("spaces:preview"sv, "spaces:blank"sv, "spaces:save"sv, "spaces:remove"sv, "spaces:note"sv, "spaces:open"sv))
            return reject("Unknown Spaces action"_string);
        if (!take_activation())
            return reject("Use a button in Spaces to continue."_string);
    }
    if (method == "spaces:preview"sv) {
        auto tabs = window_tabs();
        if (!tabs.has_value())
            return reject("Return to the window you want to save."_string);
        payload = tabs.release_value();
    }
    if (method == "spaces:save"sv && payload.has("draft"sv) && (!m_draft.has_value() || payload.get_string("draft"sv) != m_draft))
        return reject("Preview this window again."_string);

    auto result = answer(method, payload);
    if (!result.has_value() || !result->is_object())
        return reject("Spaces are unavailable."_string);

    auto& data = result->as_object();
    if (data.get_bool("ok"sv).value_or(false)) {
        if (method.is_one_of("spaces:preview"sv, "spaces:blank"sv, "spaces:takeEditor"sv)) {
            discard();
            if (auto draft = data.get_string("draft"sv); draft.has_value())
                m_draft = *draft;
        }
        if (method == "spaces:save"sv && payload.has("draft"sv))
            m_draft.clear();
        if (auto retired = data.get_string("retired"sv); retired.has_value())
            layout_changed(*retired, JsonObject {});
        if (auto space = data.get_object("space"sv); space.has_value()) {
            if (auto previous = data.get_string("sameLayoutAs"sv); previous.has_value())
                layout_changed(*previous, *space);
            if (method == "spaces:open"sv && !open_space(*space))
                return reject("Could not open this space."_string);
            data.set("live"sv, is_open(*space));
        }
    }
    reply.set("ok"sv, true);
    reply.set("result"sv, result.release_value());
    send("epoch:reply"_string, move(reply));
}

}
