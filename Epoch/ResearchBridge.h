/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

namespace Epoch {

// A web UI may propose sources for a review. Only the native document owner
// supplies view IDs, routes approved requests and advances the current read.
class ResearchBridge {
public:
    ResearchBridge(u64 owner, bool is_private);
    virtual ~ResearchBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual bool active() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual Optional<JsonObject> window_tabs() = 0;
    virtual void read_source(JsonObject) = 0;
    virtual void cancel_read() = 0;
    virtual bool open_chat(String const&) = 0;
    void finish(JsonObject, String capture, String failure = {});
    void suspend();

private:
    JsonObject call(StringView, JsonObject = {});
    void reply(JsonValue, JsonObject);
    void reject(JsonValue, String);
    void event(String, JsonValue);
    void advance(Optional<JsonValue>, JsonObject);

    u64 m_owner;
    bool m_private;
    u64 m_token { 0 };
    String m_ticket;
    String m_revision;
};

}
