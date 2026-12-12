/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/Peek/Dispatch.h>
#include <Hub/ConnectionFromUI.h>
#include <LibWebView/ViewImplementation.h>

namespace Dot::Peek {

inline void install()
{
    bind([](WebView::ViewImplementation const& source, Web::HTML::PreparedNavigationDescriptor navigation) {
        if (auto* ui = Hub::ConnectionFromUI::the())
            ui->async_dot_peek_link(source.view_id(), source.url(), move(navigation));
    });
}

}
