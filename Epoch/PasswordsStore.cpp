/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Epoch.h>
#include <EpochCoreFFI.h>

namespace Epoch {

static void store_reply(void* context, u8 const* text, size_t length)
{
    auto parsed = JsonValue::from_string(StringView { reinterpret_cast<char const*>(text), length });
    *static_cast<JsonObject*>(context) = !parsed.is_error() && parsed.value().is_object() ? move(parsed.value().as_object()) : JsonObject {};
}

JsonObject passwords_status()
{
    JsonObject result;
    FFI::epoch_core_passwords_status(&result, store_reply);
    return result;
}

bool passwords_unlock(StringView slot, ReadonlyBytes key, bool create)
{
    return FFI::epoch_core_passwords_unlock(slot.bytes().data(), slot.length(), key.data(), key.size(), create);
}

JsonObject passwords_stage_prompt(u64 view_id, StringView url, StringView username, ReadonlyBytes password)
{
    JsonObject result;
    FFI::epoch_core_passwords_stage_prompt(
        view_id,
        url.bytes().data(), url.length(),
        username.bytes().data(), username.length(),
        password.data(), password.size(),
        &result, store_reply);
    return result;
}

JsonObject passwords_commit(StringView token)
{
    JsonObject result;
    FFI::epoch_core_passwords_commit(token.bytes().data(), token.length(), &result, store_reply);
    return result;
}

JsonObject passwords_never(StringView token)
{
    JsonObject result;
    FFI::epoch_core_passwords_never(token.bytes().data(), token.length(), &result, store_reply);
    return result;
}

void passwords_dismiss(StringView token)
{
    FFI::epoch_core_passwords_dismiss(token.bytes().data(), token.length());
}

void passwords_dismiss_view(u64 view_id)
{
    FFI::epoch_core_passwords_dismiss_view(view_id);
}

JsonObject passwords_for_page(StringView page)
{
    JsonObject result;
    FFI::epoch_core_passwords_for_page(page.bytes().data(), page.length(), &result, store_reply);
    return result;
}

JsonObject passwords_fill(StringView id, StringView page)
{
    JsonObject result;
    FFI::epoch_core_passwords_fill(id.bytes().data(), id.length(), page.bytes().data(), page.length(), &result, store_reply);
    return result;
}

JsonObject passwords_list()
{
    JsonObject result;
    FFI::epoch_core_passwords_list(&result, store_reply);
    return result;
}

bool passwords_has_id(StringView id)
{
    return FFI::epoch_core_passwords_has_id(id.bytes().data(), id.length());
}

JsonObject passwords_reveal(StringView id)
{
    JsonObject result;
    FFI::epoch_core_passwords_reveal(id.bytes().data(), id.length(), &result, store_reply);
    return result;
}

JsonObject passwords_delete(StringView id)
{
    JsonObject result;
    FFI::epoch_core_passwords_delete(id.bytes().data(), id.length(), &result, store_reply);
    return result;
}

JsonObject passwords_delete_never(StringView origin)
{
    JsonObject result;
    FFI::epoch_core_passwords_delete_never(origin.bytes().data(), origin.length(), &result, store_reply);
    return result;
}

JsonObject passwords_start_over()
{
    JsonObject result;
    FFI::epoch_core_passwords_start_over(&result, store_reply);
    return result;
}

}
