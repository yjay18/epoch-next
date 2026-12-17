/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/PasswordsBridge.h>

namespace Epoch {

PasswordsBridge::PasswordsBridge(bool is_private)
    : m_private(is_private)
{
    if (!m_private) {
        m_token = register_page_sender([this](auto const& name, JsonValue const& data) {
            if (data.is_object() && data.as_object().get_string("event"sv) == "passwords:changed"sv)
                send(name, data);
        });
    }
}

PasswordsBridge::~PasswordsBridge()
{
    *m_alive = false;
    if (m_token)
        unregister_page_sender(m_token);
}

void PasswordsBridge::hide_revealed(String const& id)
{
    if (!*m_alive)
        return;
    JsonObject payload;
    payload.set("id"sv, id);
    JsonObject event;
    event.set("event"sv, "passwords:hide"_string);
    event.set("data"sv, move(payload));
    send("epoch:event"_string, JsonValue { move(event) });
}

void PasswordsBridge::receive(StringView name, JsonValue const& message)
{
    if (name != "epoch:call"sv || !message.is_object())
        return;
    auto const& request = message.as_object();
    auto req_id = request.get("id"sv).value_or(JsonValue {});
    auto reject = [this, req_id](String error) {
        JsonObject reply;
        reply.set("id"sv, req_id);
        reply.set("ok"sv, false);
        reply.set("error"sv, move(error));
        send("epoch:reply"_string, JsonValue { move(reply) });
    };
    auto reply_ok = [this, req_id](JsonValue result) {
        JsonObject reply;
        reply.set("id"sv, req_id);
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        send("epoch:reply"_string, JsonValue { move(reply) });
    };

    if (m_private)
        return reject("Passwords aren’t available in private windows."_string);
    if (is_temporary_profile())
        return reject("Saved passwords aren’t available in a temporary profile."_string);
    if (!secret_store_available())
        return reject("Saved passwords aren’t available without a system keyring."_string);

    auto method = request.get_string("method"sv).value_or(String {});
    auto payload = request.get_object("data"sv).value_or(JsonObject {});

    auto with_unlocked_store = [&](Function<void(bool unlocked, String state)> after) {
        auto status = passwords_status();
        auto state = status.get_string("state"sv).value_or(String {});
        if (state == "unlocked"sv) {
            after(true, move(state));
            return;
        }
        if (state == "empty"sv || state == "corrupt"sv) {
            after(false, move(state));
            return;
        }
        auto slot = status.get_string("slot"sv);
        if (!slot.has_value() || slot->is_empty()) {
            after(false, move(state));
            return;
        }
        unlock_store_async(*slot, false, [alive = m_alive, state = move(state), after = move(after)](bool ok) mutable {
            if (!*alive)
                return;
            after(ok, move(state));
        });
    };

    if (method == "passwords:list"sv) {
        with_unlocked_store([reply_ok, reject](bool, String state) {
            if (state == "empty"sv) {
                JsonObject empty;
                empty.set("ok"sv, true);
                empty.set("logins"sv, JsonArray {});
                empty.set("never"sv, JsonArray {});
                return reply_ok(JsonValue { move(empty) });
            }
            auto result = passwords_list();
            if (result.get_bool("ok"sv) != true && (state == "locked"sv || state == "corrupt"sv)) {
                // The file exists but cannot be unlocked (key gone or file damaged).
                JsonObject unreadable;
                unreadable.set("ok"sv, true);
                unreadable.set("unreadable"sv, true);
                unreadable.set("logins"sv, JsonArray {});
                unreadable.set("never"sv, JsonArray {});
                return reply_ok(JsonValue { move(unreadable) });
            }
            if (result.get_bool("ok"sv) != true)
                return reject(result.get_string("message"sv).value_or("Saved passwords could not be read."_string));
            return reply_ok(JsonValue { move(result) });
        });
        return;
    }

    if (method == "passwords:reveal"sv) {
        if (!take_activation())
            return reject("Select Show to view this password."_string);
        auto id = payload.get_string("id"sv).value_or(String {});
        if (id.is_empty())
            return reject("This saved password is no longer available."_string);

        cancel_auth();
        u64 gen = ++m_auth_generation;
        with_unlocked_store([this, alive = m_alive, gen, id = move(id), reject, req_id](bool unlocked, String) {
            if (!*alive || gen != m_auth_generation)
                return;
            if (!unlocked || !passwords_has_id(id))
                return reject("This saved password is no longer available."_string);

            authenticate_owner(gen, "Show a saved password in Epoch Next"_string, [this, alive, gen, id, req_id](bool ok) {
                if (!*alive || gen != m_auth_generation)
                    return;
                if (!ok) {
                    JsonObject reply;
                    reply.set("id"sv, req_id);
                    reply.set("ok"sv, false);
                    reply.set("error"sv, "Authentication was cancelled."_string);
                    send("epoch:reply"_string, JsonValue { move(reply) });
                    return;
                }
                auto result = passwords_reveal(id);
                if (result.get_bool("ok"sv) != true) {
                    JsonObject reply;
                    reply.set("id"sv, req_id);
                    reply.set("ok"sv, false);
                    reply.set("error"sv, result.get_string("message"sv).value_or("This saved password is no longer available."_string));
                    send("epoch:reply"_string, JsonValue { move(reply) });
                    return;
                }
                JsonObject reply_result;
                reply_result.set("ok"sv, true);
                reply_result.set("id"sv, id);
                reply_result.set("password"sv, result.get_string("password"sv).value_or(String {}));
                result = {};
                JsonObject reply;
                reply.set("id"sv, req_id);
                reply.set("ok"sv, true);
                reply.set("result"sv, move(reply_result));
                send("epoch:reply"_string, JsonValue { move(reply) });
                start_hide_timer(id, reveal_timeout_ms());
            });
        });
        return;
    }

    if (method == "passwords:delete"sv) {
        if (!take_activation())
            return reject("Use Delete to remove a saved password."_string);
        auto id = payload.get_string("id"sv).value_or(String {});
        if (id.is_empty())
            return reject("This saved password is no longer available."_string);
        with_unlocked_store([id = move(id), reply_ok, reject](bool unlocked, String) {
            if (!unlocked)
                return reject("This saved password is no longer available."_string);
            auto result = passwords_delete(id);
            if (result.get_bool("ok"sv) != true)
                return reject(result.get_string("message"sv).value_or("Could not delete saved password."_string));
            broadcast_event("passwords:changed"sv, JsonObject {});
            return reply_ok(JsonValue { move(result) });
        });
        return;
    }

    if (method == "passwords:deleteNever"sv) {
        if (!take_activation())
            return reject("Use Remove to update the site list."_string);
        auto origin = payload.get_string("origin"sv).value_or(String {});
        if (origin.is_empty())
            return reject("Site not found."_string);
        with_unlocked_store([origin = move(origin), reply_ok, reject](bool unlocked, String) {
            if (!unlocked)
                return reject("Site not found."_string);
            auto result = passwords_delete_never(origin);
            if (result.get_bool("ok"sv) != true)
                return reject(result.get_string("message"sv).value_or("Site not found."_string));
            broadcast_event("passwords:changed"sv, JsonObject {});
            return reply_ok(JsonValue { move(result) });
        });
        return;
    }

    if (method == "passwords:startOver"sv) {
        if (!take_activation())
            return reject("Use Start over to begin a new list."_string);
        with_unlocked_store([reply_ok, reject](bool unlocked, String) {
            if (unlocked)
                return reject("Saved passwords are already readable."_string);
            auto result = passwords_start_over();
            if (result.get_bool("ok"sv) != true)
                return reject(result.get_string("message"sv).value_or("Could not start over."_string));
            broadcast_event("passwords:changed"sv, JsonObject {});
            return reply_ok(JsonValue { move(result) });
        });
        return;
    }

    reject("Unknown passwords action"_string);
}

}
