/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/CompareBridge.h>

namespace Epoch {

CompareBridge::CompareBridge(u64 owner, bool is_private)
    : m_owner(owner)
    , m_private(is_private)
{
    if (is_private)
        return;
    m_token = register_page_sender([this](auto const& name, JsonValue const& payload) {
        if (name != "epoch:event"sv || !payload.is_object() || payload.as_object().get_string("event"sv) != "chat:enabled"sv)
            return;
        auto data = payload.as_object().get_object("data"sv);
        event("compare:enabled"_string, data.has_value() && data->get_bool("enabled"sv).value_or(false));
    });
}

CompareBridge::~CompareBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
    if (!m_private)
        (void)call("compare:close"sv);
}

JsonObject CompareBridge::call(StringView method, JsonObject data)
{
    data.set("owner"sv, m_owner);
    auto result = answer(method, move(data));
    if (result.has_value() && result->is_object())
        return result->as_object();
    return {};
}

void CompareBridge::event(String name, JsonValue data)
{
    JsonObject message;
    message.set("event"sv, move(name));
    message.set("data"sv, move(data));
    send("epoch:event"_string, move(message));
}

void CompareBridge::reply(JsonValue id, JsonObject result)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, true);
    response.set("result"sv, move(result));
    send("epoch:reply"_string, move(response));
}

void CompareBridge::reject(JsonValue id, String error)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, false);
    response.set("error"sv, move(error));
    send("epoch:reply"_string, move(response));
}

void CompareBridge::receive(StringView name, JsonValue const& data)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto id = request.get("id"sv).value_or(JsonValue {});
    if (m_private)
        return reject(id, "Compare isn’t available in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    if (method == "compare:status"sv) {
        JsonObject result;
        result.set("ok"sv, true);
        // A native selection can prefill the picker in its destination
        // document once. Reading these tabs still requires a new gesture.
        if (auto tabs = selected_tabs(); tabs.has_value()) {
            tabs->set("preselected"sv, true);
            result.set("offer"sv, call("compare:list"sv, tabs.release_value()));
        }
        return reply(id, move(result));
    }
    if (method == "compare:cancel"sv || method == "compare:clear"sv) {
        if (m_pending.has_value())
            failed(m_step, "Stopped"_string);
        if (method == "compare:clear"sv)
            (void)call("compare:close"sv);
        JsonObject result;
        result.set("ok"sv, true);
        return reply(id, move(result));
    }
    if (!method.is_one_of("compare:list"sv, "compare:begin"sv, "compare:find"sv, "compare:note"sv, "compare:chat"sv))
        return reject(id, "Unknown comparison action"_string);
    if (m_pending.has_value())
        return reject(id, "A comparison is running"_string);
    if (!take_activation())
        return reject(id, "Use a button in Compare tabs to continue."_string);

    auto fields = request.get_object("data"sv).value_or(JsonObject {});
    if (method == "compare:list"sv) {
        auto tabs = window_tabs();
        if (!tabs.has_value())
            return reject(id, "Select this tab and try again."_string);
        return reply(id, call(method, tabs.release_value()));
    }
    auto result = call(method, move(fields));
    if (method == "compare:begin"sv)
        return advance(move(id), move(result));
    if (method == "compare:chat"sv && result.get_bool("ok"sv).value_or(false)) {
        auto token = result.get_string("id"sv).value_or(String {});
        if (token.is_empty() || !open_chat(token)) {
            (void)answer("chat:discard"sv, move(result));
            return reject(id, "Select this tab and try again."_string);
        }
        // The attachment ID goes to the new Chat document, never to the requester.
        result = {};
        result.set("ok"sv, true);
    }
    reply(move(id), move(result));
}

void CompareBridge::advance(JsonValue id, JsonObject result)
{
    if (!result.has("next"sv))
        return reply(move(id), move(result));
    auto next = result.get_object("next"sv);
    if (!next.has_value() || !next->get_string("step"sv).has_value())
        return reject(id, "Unable to compare tabs"_string);
    m_pending = move(id);
    m_step = next->get_string("step"sv).value();
    JsonObject progress;
    progress.set("done"sv, result.get("done"sv).value_or(JsonValue {}));
    progress.set("total"sv, result.get("total"sv).value_or(JsonValue {}));
    event("compare:progress"_string, move(progress));
    read_tab(next.release_value());
}

void CompareBridge::ready(JsonObject next, String capture)
{
    if (!m_pending.has_value() || next.get_string("step"sv) != m_step)
        return;
    m_step = {};
    auto id = m_pending.release_value();
    next.set("capture"sv, move(capture));
    advance(move(id), call("compare:step"sv, move(next)));
}

void CompareBridge::failed(StringView step, String message)
{
    if (!m_pending.has_value() || step != m_step)
        return;
    m_step = {};
    (void)call("compare:cancel"sv);
    reject(m_pending.release_value(), move(message));
}

}
