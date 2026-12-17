/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

namespace Epoch {

enum class Reference { Tour, Guide };

// Neither reference document can submit commands or access profile data.
// The private flag is always supplied by the owning browser view.
inline void dispatch_reference_message(Reference page, StringView name, JsonValue const& data, bool is_private, PageMessageSender const& send)
{
    if (name != "epoch:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, false);
    auto method = request.get_string("method"sv).value_or(String {});
    auto trusted = page == Reference::Tour ? method == "tour:practice"sv : method.is_one_of("bar:guide"sv, "hello"sv);
    if (trusted) {
        auto body = request.get_object("data"sv).value_or(JsonObject {});
        body.set("private"sv, is_private);
        if (auto result = answer(method, move(body)); result.has_value()) {
            reply.set("ok"sv, true);
            reply.set("result"sv, result.release_value());
        } else
            reply.set("error"sv, "Try a shorter search."_string);
    } else {
        reply.set("error"sv, "This page only uses built-in examples."_string);
    }
    send("epoch:reply"_string, move(reply));
}

}
