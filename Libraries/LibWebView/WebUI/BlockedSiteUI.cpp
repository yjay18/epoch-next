/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/BlockedSiteUI.h>

namespace WebView {

void BlockedSiteUI::register_interfaces()
{
    register_interface("loadBlockedSiteWarning"sv, [this](auto const&) {
        load_blocked_site_warning();
    });
    register_interface("goBack"sv, [this](auto const& data) {
        go_back(data);
    });
    register_interface("continueAnyway"sv, [this](auto const& data) {
        continue_anyway(data);
    });
}

ViewImplementation* BlockedSiteUI::view() const
{
    if (!has_client())
        return nullptr;

    auto* page = client().page(page_id());
    if (!page || !page->displays_tab())
        return nullptr;
    return &page->view();
}

void BlockedSiteUI::load_blocked_site_warning()
{
    auto* view = this->view();
    if (!view || !view->content_blocker_warning().has_value()) {
        async_send_message("loadBlockedSiteWarning"sv, JsonValue {});
        return;
    }

    auto const& warning = *view->content_blocker_warning();

    JsonObject object;
    object.set("url"sv, warning.url.serialize());
    object.set("host"sv, warning.url.serialized_host());
    object.set("listName"sv, warning.list_name);
    object.set("isDangerous"sv, warning.is_dangerous);
    object.set("token"sv, warning.token);
    async_send_message("loadBlockedSiteWarning"sv, move(object));
}

void BlockedSiteUI::go_back(JsonValue const& data)
{
    auto* view = this->view();
    if (!view)
        return;

    StringView token;
    if (data.is_object()) {
        if (auto value = data.as_object().get_string("token"sv); value.has_value())
            token = *value;
    }
    view->go_back_from_content_blocker_warning({}, token);
}

void BlockedSiteUI::continue_anyway(JsonValue const& data)
{
    if (!data.is_object())
        return;

    auto url_string = data.as_object().get_string("url"sv);
    auto token = data.as_object().get_string("token"sv);
    if (!url_string.has_value() || !token.has_value())
        return;

    auto url = URL::Parser::basic_parse(*url_string);
    if (!url.has_value())
        return;

    if (auto* view = this->view())
        view->continue_past_content_blocker_warning({}, *url, *token);
}

}
