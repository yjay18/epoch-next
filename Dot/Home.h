/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#pragma once

#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace Ladybird {

enum class HomeArrival {
    Home,
    Window,
    Tab,
};

// About pages still load as static resources. Only the browser knows when
// the user actually opens a new tab or returns to Home.
URL::URL dot_home_address(WebView::IsPrivate, HomeArrival);
URL::URL dot_resolve_home(URL::URL const&, WebView::IsPrivate, HomeArrival);
bool dot_is_new_tab(URL::URL const& current, URL::URL const& configured);

}
