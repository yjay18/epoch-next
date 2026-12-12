/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonObject.h>
#include <Dot/Dot.h>

namespace Dot {

// A practice page has exactly one stateless message. In particular it must
// never acquire the normal pages' save, export, settings or provider calls.
inline void dispatch_tour_message(StringView name, JsonValue const& data, bool is_private, PageMessageSender const& send)
{
    if (name != "dot:call"sv || !data.is_object())
        return;
    auto const& request = data.as_object();
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, false);
    if (request.get_string("method"sv) == "tour:practice"sv) {
        auto body = request.get_object("data"sv).value_or(JsonObject {});
        body.set("private"sv, is_private);
        if (auto result = answer("tour:practice"sv, move(body)); result.has_value()) {
            reply.set("ok"sv, true);
            reply.set("result"sv, result.release_value());
        }
    } else {
        reply.set("error"sv, "This tour only uses built-in examples."_string);
    }
    send("dot:reply"_string, move(reply));
}

}
