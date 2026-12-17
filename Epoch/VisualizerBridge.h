/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <LibCore/ElapsedTimer.h>

namespace Epoch {

// A page sees labels and one-use choices. Only the native adapter can submit
// playback levels, and it may have at most one outstanding request.
class VisualizerBridge {
public:
    VisualizerBridge(u64 owner, bool is_private);
    virtual ~VisualizerBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual Optional<JsonObject> window_tabs() = 0;
    virtual bool connect_tab(JsonObject const&) = 0;
    virtual Optional<u64> receiver() { return {}; }
    virtual bool move_player(bool, String const&) { return false; }
    virtual bool visit_source() { return false; }
    virtual bool dismiss_mini() { return false; }
    bool accept_launch();
    void disconnect_source(String const& reason);
    bool idle() const { return m_mode == Mode::Stopped; }
    virtual void release_meter(bool forget_source) = 0;
    virtual void request_levels(u64 generation, bool with_clock) = 0;
    void levels_ready(u64 generation, ByteString, Optional<u64> position_ms = {});
    void source_lost(u64 generation);

private:
    enum class Mode { Stopped,
        Preview,
        Tab };
    JsonObject call(StringView, JsonObject = {});
    Optional<JsonObject> claim();
    void reply(JsonValue, JsonObject);
    void reject(JsonValue, String);
    void cancel_frame(bool forget_source = true);
    void next_frame(JsonValue, bool);

    u64 m_owner;
    bool m_private;
    u64 m_token { 0 };
    Mode m_mode { Mode::Stopped };
    Optional<JsonValue> m_pending;
    bool m_reduce { false };
    bool m_lyrics { false };
    u64 m_generation { 0 };
    Core::ElapsedTimer m_since_request;
};

}
