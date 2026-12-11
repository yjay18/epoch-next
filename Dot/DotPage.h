/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <UI/Qt/WebUIPage.h>

class QMenu;

namespace Ladybird {

// Generic native page that forwards page messages with JSON data to Dot's Rust core, returns replies,
// and receives pushed Rust events for every open Dot page.
class DotPage final : public WebUIPage {
public:
    explicit DotPage(u64 web_ui_id, bool allow_notes, WebView::IsPrivate);
    virtual ~DotPage() override;

    virtual void received_message(String const& name, JsonValue const& data) override;

private:
    bool m_private;
    bool m_allow_notes;
    u64 m_sender_token { 0 };
};

void register_dot_pages(WebUIPages&);
void adjust_dot_help_menu(QMenu&);

}
