/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <UI/Qt/WebUIPage.h>

class QMenu;

namespace Ladybird {

// Generic native page that forwards page messages with JSON data to Dot's Rust core and returns its JSON replies.
class DotPage final : public WebUIPage {
public:
    explicit DotPage(u64 web_ui_id)
        : WebUIPage(web_ui_id)
    {
    }

    virtual void received_message(String const& name, JsonValue const& data) override;
};

void register_dot_pages(WebUIPages&);
void adjust_dot_help_menu(QMenu&);

}
