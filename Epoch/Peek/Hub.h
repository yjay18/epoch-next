/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Peek/Dispatch.h>
#include <Hub/ConnectionFromUI.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch::Peek {

inline void install()
{
    bind([](WebView::ViewImplementation const& source, Web::HTML::PreparedNavigationDescriptor navigation) {
        if (auto* ui = Hub::ConnectionFromUI::the())
            ui->async_epoch_peek_link(source.view_id(), source.url(), move(navigation));
    });
}

}
