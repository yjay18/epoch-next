/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/ResearchBridge.h>

namespace Epoch {

ResearchBridge::ResearchBridge(u64 owner, bool is_private)
    : m_owner(owner)
    , m_private(is_private)
{
    if (is_private)
        return;
    m_token = register_page_sender([this](auto const& name, JsonValue const& payload) {
        if (name != "epoch:event"sv || !payload.is_object())
            return;
        auto kind = payload.as_object().get_string("event"sv);
        if (kind == "research:reminders"sv)
            return event("research:reminders"_string, JsonObject {});
        if (kind == "research:openLibrary"sv && active())
            return event("research:openLibrary"_string, JsonObject {});
        if (kind != "chat:enabled"sv)
            return;
        auto data = payload.as_object().get_object("data"sv);
        event("research:enabled"_string, data.has_value() && data->get_bool("enabled"sv).value_or(false));
    });
}

ResearchBridge::~ResearchBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
    if (!m_private)
        (void)call("research:close"sv);
}

JsonObject ResearchBridge::call(StringView method, JsonObject data)
{
    data.set("owner"sv, m_owner);
    auto result = answer(method, move(data));
    if (result.has_value() && result->is_object())
        return result->as_object();
    return {};
}

void ResearchBridge::event(String name, JsonValue data)
{
    JsonObject message;
    message.set("event"sv, move(name));
    message.set("data"sv, move(data));
    send("epoch:event"_string, move(message));
}

void ResearchBridge::reply(JsonValue id, JsonObject result)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, true);
    response.set("result"sv, move(result));
    send("epoch:reply"_string, move(response));
}

void ResearchBridge::reject(JsonValue id, String error)
{
    JsonObject response;
    response.set("id"sv, move(id));
    response.set("ok"sv, false);
    response.set("error"sv, move(error));
    send("epoch:reply"_string, move(response));
}

void ResearchBridge::receive(StringView name, JsonValue const& data)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    auto id = request.get("id"sv).value_or(JsonValue {});
    if (m_private)
        return reject(id, "Research isn’t available in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    if (!method.is_one_of("research:init"sv, "research:reset"sv, "research:list"sv, "research:plan"sv, "research:edit"sv,
            "research:due"sv, "research:routines"sv, "research:saveRoutine"sv, "research:loadRoutine"sv, "research:editRoutine"sv, "research:skipRoutine"sv, "research:deleteRoutine"sv,
            "research:start"sv, "research:pause"sv, "research:resume"sv, "research:stop"sv, "research:note"sv, "research:chat"sv))
        return reject(id, "Unknown research action"_string);
    auto interrupt = method.is_one_of("research:pause"sv, "research:stop"sv, "research:reset"sv);
    auto read_only = method.is_one_of("research:routines"sv, "research:due"sv);
    if (!interrupt && method != "research:init"sv && (!active() || (!read_only && !take_activation())))
        return reject(id, "Select this tab and use a button to continue."_string);
    auto fields = request.get_object("data"sv).value_or(JsonObject {});
    if (method.is_one_of("research:list"sv, "research:loadRoutine"sv)) {
        auto tabs = window_tabs();
        if (!tabs.has_value())
            return reject(id, "Select this tab and try again."_string);
        tabs->set("revision"sv, fields.get("revision"sv).value_or(JsonValue {}));
        if (method == "research:loadRoutine"sv) {
            tabs->set("id"sv, fields.get("id"sv).value_or(JsonValue {}));
            tabs->set("version"sv, fields.get("version"sv).value_or(JsonValue {}));
        }
        return reply(id, call(method, tabs.release_value()));
    }
    auto result = call(method, move(fields));
    if (result.get_bool("ok"sv).value_or(false)) {
        if (interrupt) {
            m_ticket = {};
            cancel_read();
        }
        if (method == "research:chat"sv) {
            auto token = result.get_string("id"sv).value_or(String {});
            if (token.is_empty() || !open_chat(token)) {
                (void)answer("chat:discard"sv, move(result));
                return reject(id, "Select this tab and try again."_string);
            }
            result = {};
            result.set("ok"sv, true);
        }
        if (method.is_one_of("research:start"sv, "research:resume"sv))
            return advance(move(id), move(result));
    }
    reply(move(id), move(result));
}

void ResearchBridge::advance(Optional<JsonValue> id, JsonObject state)
{
    // get_object() borrows storage inside state. Own the native-only input
    // before removing it from the copy that goes to the document.
    Optional<JsonObject> next;
    if (auto step = state.get_object("next"sv); step.has_value())
        next = move(*step);
    state.remove("next"sv);
    m_ticket = next.has_value() ? next->get_string("ticket"sv).value_or(String {}) : String {};
    m_revision = state.get_string("revision"sv).value_or(String {});
    if (id.has_value())
        reply(id.release_value(), move(state));
    else
        event("research:progress"_string, move(state));
    if (next.has_value() && !m_ticket.is_empty())
        read_source(next.release_value());
}

void ResearchBridge::finish(JsonObject next, String capture, String failure)
{
    if (m_ticket.is_empty() || next.get_string("ticket"sv) != m_ticket)
        return;
    if (!active())
        return suspend();
    m_ticket = {};
    if (failure.is_empty())
        next.set("capture"sv, move(capture));
    else
        next.set("failure"sv, move(failure));
    advance({}, call("research:step"sv, move(next)));
}

void ResearchBridge::suspend()
{
    if (m_ticket.is_empty())
        return;
    m_ticket = {};
    cancel_read();
    JsonObject fields;
    fields.set("revision"sv, m_revision);
    advance({}, call("research:pause"sv, move(fields)));
}

}
