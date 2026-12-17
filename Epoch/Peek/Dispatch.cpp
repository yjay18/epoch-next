/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Peek/Dispatch.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch::Peek {

static Handler s_handler;

void bind(Handler handler)
{
    s_handler = handler;
}

bool dispatch(WebView::ViewImplementation& view, Web::HTML::PreparedNavigationDescriptor& navigation, Function<bool()> take_input)
{
    if (!s_handler)
        return false;
    // The renderer supplies the descriptor, never the authority. Require
    // the same outstanding native click as opening a link in a new tab.
    if (view.session().is_epoch_task() || !take_input())
        return true;
    if (navigation.url.scheme().is_one_of("https"sv, "http"sv) && !navigation.url.includes_credentials())
        s_handler(view, move(navigation));
    return true;
}

}
