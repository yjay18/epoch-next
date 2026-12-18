/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/WebUI.h>

namespace WebView {

// Only about:blocked can answer the warning: the UI process assigns it a WebUI process shared with no web page.
class BlockedSiteUI final : public WebUI {
    WEB_UI(BlockedSiteUI);

private:
    virtual void register_interfaces() override;

    ViewImplementation* view() const;

    void load_blocked_site_warning();
    void go_back(JsonValue const&);
    void continue_anyway(JsonValue const&);
};

}
