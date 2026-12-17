/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

namespace Epoch {

// A preview lives only as long as its document. WebUI supplies indices into it,
// never destinations for the native window or URLs to write into the catalog.
class SpacesBridge {
public:
    explicit SpacesBridge(bool is_private);
    virtual ~SpacesBridge();
    void receive(StringView, JsonValue const&);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual Optional<JsonObject> window_tabs() = 0;
    virtual bool open_space(JsonObject const&) = 0;
    virtual bool is_open(JsonObject const&) = 0;
    virtual void layout_changed(String const&, JsonObject const&) { }

private:
    void discard();
    bool m_private;
    u64 m_token { 0 };
    Optional<String> m_draft;
};

}
