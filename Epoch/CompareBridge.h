/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

namespace Epoch {

// A document can pick opaque IDs returned by the browser. The browser alone
// supplies view IDs, page titles, addresses and the output of the renderer.
class CompareBridge {
public:
    CompareBridge(u64 owner, bool is_private);
    virtual ~CompareBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual Optional<JsonObject> window_tabs() = 0;
    virtual Optional<JsonObject> selected_tabs() { return {}; }
    virtual void read_tab(JsonObject) = 0;
    virtual bool open_chat(String const&) = 0;
    void ready(JsonObject, String capture);
    void failed(StringView step, String message);

private:
    JsonObject call(StringView, JsonObject = {});
    void reply(JsonValue, JsonObject);
    void reject(JsonValue, String);
    void advance(JsonValue, JsonObject);
    void event(String, JsonValue);

    u64 m_owner;
    bool m_private;
    u64 m_token { 0 };
    Optional<JsonValue> m_pending;
    String m_step;
};

}
