/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/DashboardBridge.h>

namespace Epoch {

DashboardBridge::DashboardBridge(bool is_private, Function<bool()> activate, PageMessageSender send, NativeAction action, BrowserSource source)
    : m_private(is_private)
    , m_activate(move(activate))
    , m_send(move(send))
    , m_action(move(action))
    , m_source(move(source))
{
    if (m_private)
        return;
    m_token = register_page_sender([this](auto const& name, JsonValue const& data) {
        if (!data.is_object() || name != "epoch:event"sv)
            return;
        auto event = data.as_object().get_string("event"sv).value_or(String {});
        if (event.is_one_of("dashboard:changed"sv, "dashboard:inbox"sv)) {
            m_send(name, data);
            return;
        }
        // Only invalidate the corresponding widget. Never forward another page's payload.
        bool usage = event.is_one_of("chat:usage"sv, "chat:enabled"sv, "chat:settings"sv, "chat:changed"sv);
        if (!usage && !event.is_one_of("docs:changed"sv, "reading:changed"sv, "spaces:changed"sv, "lab:changed"sv))
            return;
        JsonObject notice;
        notice.set("event"sv, "dashboard:source"_string);
        notice.set("data"sv, usage ? "spend"_string : event == "docs:changed"sv ? "notes"_string : event == "reading:changed"sv ? "reading"_string : event == "lab:changed"sv ? "insights"_string : "spaces"_string);
        m_send(name, move(notice));
    });
}

DashboardBridge::~DashboardBridge()
{
    if (m_token)
        unregister_page_sender(m_token);
}

void DashboardBridge::receive(StringView name, JsonValue const& message)
{
    if (name != "epoch:call"sv || !message.is_object())
        return;
    auto const& request = message.as_object();
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    auto reject = [&](String error) {
        reply.set("ok"sv, false);
        reply.set("error"sv, move(error));
        m_send("epoch:reply"_string, move(reply));
    };
    if (m_private)
        return reject("Dashboards aren’t available in private windows."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    if (method.is_one_of("dashboard:browserRead"sv, "dashboard:browserOpen"sv)) {
        auto fields = request.get_object("data"sv);
        if (!m_source || !fields.has_value())
            return reject("Browser data is unavailable."_string);
        auto kind = fields->get_string("kind"sv).value_or(String {});
        Optional<String> key;
        if (method == "dashboard:browserOpen"sv) {
            auto input = fields->get_string("key"sv);
            if (!kind.is_one_of("recent"sv, "tabs"sv, "bookmarks"sv) || !input.has_value() || input->bytes().size() != 64 || !m_activate())
                return reject("Choose an item on this dashboard."_string);
            key = *input;
        }
        auto allowed = answer("dashboard:browserAllowed"sv, *fields);
        if (!allowed.has_value() || !allowed->is_object() || allowed->as_object().get_bool("ok"sv) != true)
            return reject("Refresh this dashboard and try again."_string);
        auto result = m_source(kind, key);
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        m_send("epoch:reply"_string, move(reply));
        return;
    }
    if (method == "dashboard:insights"sv) {
        JsonObject query;
        query.set("board"sv, request.get_object("data"sv).value_or(JsonObject {}).get_string("board"sv).value_or(String {}));
        m_jobs.submit("insights"sv, move(query), [this, reply = move(reply)](JsonValue result) mutable {
            reply.set("ok"sv, result.is_object());
            reply.set("result"sv, move(result));
            m_send("epoch:reply"_string, move(reply));
        });
        return;
    }
    if (!method.is_one_of("dashboard:get"sv, "dashboard:takeDraft"sv, "dashboard:notes"sv, "dashboard:spaces"sv, "dashboard:reading"sv, "dashboard:inbox"sv, "dashboard:inboxRead"sv, "dashboard:clockRead"sv, "dashboard:clockZones"sv, "dashboard:activity"sv, "dashboard:focusRead"sv)) {
        if (!method.is_one_of("dashboard:note"sv, "dashboard:layout"sv, "dashboard:undoLayout"sv, "dashboard:create"sv, "dashboard:remove"sv, "dashboard:timer"sv,
                "dashboard:addTask"sv, "dashboard:check"sv, "dashboard:removeTask"sv, "dashboard:renameTask"sv, "dashboard:clearDone"sv,
                "dashboard:inboxAdd"sv, "dashboard:inboxDelete"sv, "dashboard:inboxUndo"sv, "dashboard:inboxNote"sv,
                "dashboard:watchPause"sv, "dashboard:watchRemove"sv, "dashboard:watchAck"sv, "dashboard:watchSettings"sv,
                "dashboard:watchOpen"sv, "dashboard:watchCheck"sv,
                "dashboard:clockSet"sv, "dashboard:countSet"sv, "dashboard:countRemove"sv,
                "dashboard:habitAdd"sv, "dashboard:habitRename"sv, "dashboard:habitToggle"sv, "dashboard:habitRemove"sv,
                "dashboard:focusConfigure"sv, "dashboard:focusStart"sv, "dashboard:focusSleep"sv,
                "dashboard:addLink"sv, "dashboard:removeLink"sv))
            return reject("Unknown dashboard action."_string);
        if (!m_activate())
            return reject("Use a dashboard control to continue."_string);
    }
    if (method.is_one_of("dashboard:watchOpen"sv, "dashboard:watchCheck"sv, "dashboard:focusSleep"sv)) {
        if (!m_action || !m_action(method, request.get_object("data"sv).value_or(JsonObject {})))
            return reject(method == "dashboard:focusSleep"sv ? "Open this dashboard in the active tab."_string : "This value isn’t available. Reopen the watch and try again."_string);
        JsonObject status;
        status.set("ok"sv, true);
        reply.set("ok"sv, true);
        reply.set("result"sv, move(status));
        m_send("epoch:reply"_string, move(reply));
        return;
    }
    auto result = answer(method, request.get_object("data"sv).value_or(JsonObject {}));
    if (!result.has_value() || !result->is_object())
        return reject("Dashboard unavailable."_string);
    reply.set("ok"sv, true);
    reply.set("result"sv, result.release_value());
    m_send("epoch:reply"_string, move(reply));
}

}
