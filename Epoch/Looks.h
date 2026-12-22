/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebUIPage.h>

namespace Epoch {

// A read-only native cache. Repainting never performs an IPC or Rust call.
struct FrameColors {
    Ladybird::Theme::ChromeColors chrome;
    Ladybird::Theme::PanelColors panel;
    QColor accent;
    QColor fill;
    int radius;
    JsonObject page;
};

Optional<bool> look_mode();
FrameColors const* look_colors(bool dark);
void refresh_look();
void initialize_looks();

}

namespace Ladybird {

class WebContentView;

// Only regular internal Epoch Next documents receive colors. No theme ever runs in
// the browsing surface or sees a web address, page title or private session.
class ThemedPage : public WebUIPage {
public:
    ThemedPage(u64 id, WebView::IsPrivate, bool preview = false);
    virtual ~ThemedPage() override;
    virtual void received_message(String const&, JsonValue const&) final override;
    virtual void received_epoch_message(String const&, JsonValue const&) = 0;
    void update_look();
    static bool request_paper(WebContentView&, String nonce);
    static bool request_focus(WebContentView&);
    static bool request_notes_open_in_tab(WebContentView&);
    static bool request_notes_leave(WebContentView&);

private:
    static bool send_notes_event(WebContentView&, StringView name);
    static bool request_control(WebContentView&, String event, String data);
    bool m_regular;
    bool m_preview;
    bool m_ready { false };
};

}
