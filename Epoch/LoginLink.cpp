/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Memory.h>
#include <AK/NeverDestroyed.h>
#include <AK/Vector.h>
#include <Epoch/Epoch.h>
#include <EpochCoreFFI.h>

namespace Epoch {

static void store_reply(void* context, u8 const* text, size_t length)
{
    auto parsed = JsonValue::from_string(StringView { reinterpret_cast<char const*>(text), length });
    *static_cast<JsonObject*>(context) = !parsed.is_error() && parsed.value().is_object() ? move(parsed.value().as_object()) : JsonObject {};
}

JsonObject link_status(bool temporary)
{
    JsonObject status;
    FFI::epoch_core_link_status(temporary, &status, store_reply);
    return status;
}

static JsonObject link_set(bool on, Optional<StringView> profile, bool temporary)
{
    JsonObject status;
    FFI::epoch_core_link_set(on, profile.has_value() ? profile->bytes().data() : nullptr, profile.has_value() ? profile->length() : 0, temporary, &status, store_reply);
    return status;
}

static JsonObject link_unlock(Optional<ByteBuffer> secret, bool temporary, bool off_on_failure)
{
    JsonObject result;
    FFI::epoch_core_link_unlock(secret.has_value() ? secret->data() : nullptr, secret.has_value() ? secret->size() : 0, temporary, off_on_failure, &result, store_reply);
    if (secret.has_value())
        secure_zero(secret->data(), secret->size());
    return result;
}

static bool s_unlocking;
static Vector<Function<void(JsonObject)>>& unlock_waiters()
{
    static NeverDestroyed<Vector<Function<void(JsonObject)>>> s_waiters;
    return *s_waiters;
}

static void finish_unlock(JsonObject const& result)
{
    s_unlocking = false;
    auto waiters = move(unlock_waiters());
    for (auto& waiter : waiters)
        waiter(result);
}

void begin_link_unlock(bool temporary, bool off_on_failure, KeychainReader const& read_keychain, Function<void(JsonObject)> done)
{
    auto status = link_status(temporary);
    if (status.get_bool("on"sv) != true)
        return done(move(status));
    unlock_waiters().append(move(done));
    if (s_unlocking)
        return;
    s_unlocking = true;
    // Rust names no service in fixture mode (EPOCH_IMPORT_FROM): it then reads
    // EPOCH_LINK_SECRET itself and the Keychain is never consulted.
    auto service = status.get_string("service"sv);
    if (!service.has_value() || !read_keychain)
        return finish_unlock(link_unlock({}, temporary, off_on_failure));
    // A refusal reaches Rust as no secret, so the settings status keeps its reason.
    read_keychain(*service, [temporary, off_on_failure](Optional<ByteBuffer> secret) {
        finish_unlock(link_unlock(move(secret), temporary, off_on_failure));
    });
}

JsonObject link_logins(StringView page, bool temporary)
{
    JsonObject result;
    FFI::epoch_core_link_logins(page.bytes().data(), page.length(), temporary, &result, store_reply);
    return result;
}

JsonObject link_fill(StringView id, StringView page, bool temporary)
{
    JsonObject result;
    FFI::epoch_core_link_fill(id.bytes().data(), id.length(), page.bytes().data(), page.length(), temporary, &result, store_reply);
    return result;
}

JsonObject link_page_call(StringView method, JsonObject const& data, LinkCaller caller, KeychainReader const& read_keychain)
{
    auto refuse = [](StringView message) {
        JsonObject result;
        result.set("ok"sv, false);
        result.set("message"sv, MUST(String::from_utf8(message)));
        return result;
    };
    if (!caller.settings_page)
        return refuse("This action is unavailable on this page"sv);
    JsonObject result;
    if (method == "link:enable"sv) {
        // Turning on is the consent step: the Keychain prompt follows the click.
        if (!caller.activated)
            return refuse("Turn on the switch to continue"sv);
        auto profile = data.get_string("profile"sv);
        result = link_set(true, profile.has_value() ? Optional<StringView> { profile->bytes_as_string_view() } : OptionalNone {}, caller.temporary);
        if (result.get_bool("ok"sv) == false)
            return result;
        begin_link_unlock(caller.temporary, true, read_keychain, [](JsonObject) { });
        result = link_status(caller.temporary);
    } else if (method == "link:disable"sv) {
        result = link_set(false, {}, caller.temporary);
    } else if (method == "link:status"sv) {
        result = link_status(caller.temporary);
    } else {
        return refuse("Unknown action"sv);
    }
    result.remove("service"sv);
    result.set("unlocking"sv, s_unlocking);
    return result;
}

}
