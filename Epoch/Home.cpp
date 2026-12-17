/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/Home.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/Settings.h>

namespace Ladybird {

URL::URL epoch_home_address(WebView::IsPrivate privacy, HomeArrival arrival)
{
    JsonObject request;
    request.set("private"sv, privacy == WebView::IsPrivate::Yes);
    request.set("kind"sv, arrival == HomeArrival::Tab ? "tab"_string : arrival == HomeArrival::Window ? "window"_string
                                                                                                      : "home"_string);
    auto reply = Epoch::answer("home:arrive"sv, move(request));
    if (reply.has_value() && reply->is_string() && Epoch::is_home_url(reply->as_string())) {
        if (auto parsed = URL::Parser::basic_parse(reply->as_string()); parsed.has_value())
            return parsed.release_value();
    }
    return WebView::Settings::default_new_tab_page_url();
}

static bool shuffled(URL::URL const& url)
{
    return url.scheme() == "about"sv && url.query().has_value() && url.query()->starts_with("design=shuffle"sv) && Epoch::is_home_url(url.serialize());
}

URL::URL epoch_resolve_home(URL::URL const& url, WebView::IsPrivate privacy, HomeArrival arrival)
{
    // Ordinary requests and custom new-tab pages take the normal path.
    if (!shuffled(url))
        return url;
    return epoch_home_address(privacy, arrival);
}

bool epoch_is_new_tab(URL::URL const& current, URL::URL const& configured)
{
    return current == configured || (current.scheme() == "about"sv && shuffled(configured) && Epoch::is_home_url(current.serialize()));
}

}
