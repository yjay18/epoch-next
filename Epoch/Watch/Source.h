/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Presentation.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Watch {

inline Optional<JsonObject> source(WebContentView& view, bool foreground)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || view.is_private() == WebView::IsPrivate::Yes || epoch_presenting(*window) || view.is_loading() || !view.view_id() || view.web_content_pid() <= 0
        || view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone)
        || !view.url().scheme().is_one_of("http"sv, "https"sv) || view.url().includes_credentials())
        return {};
    if (foreground && (!window->current_tab() || &window->view() != &view || !view.isVisible() || window->isMinimized()))
        return {};
    auto address = view.url().serialize();
    auto title = view.title().utf16_view();
    if (address.bytes().size() > 4096 || title.length_in_code_units() > 1024)
        return {};
    auto decoded = title.to_utf8(AllowLonelySurrogates::No);
    if (decoded.is_error())
        return {};
    JsonObject result;
    result.set("url"sv, AK::move(address));
    result.set("title"sv, decoded.release_value());
    result.set("private"sv, false);
    return result;
}

}
