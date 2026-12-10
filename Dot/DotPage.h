/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <UI/Qt/WebUIPage.h>

namespace Ladybird {

// about:dot, which shows that Dot's pages reach its Rust core: the page asks, and shows the core's answer.
class DotPage final : public WebUIPage {
public:
    explicit DotPage(u64 web_ui_id)
        : WebUIPage(web_ui_id)
    {
    }

    virtual void received_message(String const& name, JsonValue const& data) override;
};

void register_dot_pages(WebUIPages&);

}
