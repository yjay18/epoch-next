/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <LibWebView/Autocomplete.h>

namespace Epoch {

// A matched command completes locally, before consulting bookmarks, history or a
// remote suggestions service. An empty set consumes e.g. a private chat draft.
inline Optional<Vector<WebView::AutocompleteSuggestion>> command_suggestions(String const& input, size_t limit, WebView::IsPrivate is_private)
{
    auto text = input.bytes_as_string_view().trim_whitespace();
    if (!text.starts_with('/'))
        return {};
    Vector<WebView::AutocompleteSuggestion> rows;
    if (text.length() > 4096)
        return rows;
    JsonObject request;
    request.set("input"sv, input);
    request.set("private"sv, is_private == WebView::IsPrivate::Yes);
    request.set("limit"sv, static_cast<u64>(limit));
    auto response = answer("bar:commands"sv, move(request));
    if (!response.has_value() || !response->is_array())
        return {};
    for (auto const& item : response->as_array().values()) {
        auto const& row = item.as_object();
        rows.append(WebView::AutocompleteSuggestion {
            .source = WebView::AutocompleteSuggestionSource::LiteralURL,
            .text = row.get_bool("draft"sv).value_or(false) ? input : row.get_string("url"sv).value(),
            .title = row.get_string("title"sv).value(),
            .subtitle = row.get_string("command"sv).value(),
            .favicon_png = {},
            .highlight_input = {},
            .relevance = 1100,
            .is_verbatim = row.get_bool("exact"sv).value_or(false),
            .can_be_automatically_selected = text != "/"sv,
        });
    }
    return rows;
}

inline bool command_engagement(WebView::OmniboxEngagement const& engagement)
{
    return engagement.input.bytes_as_string_view().trim_whitespace().starts_with('/')
        || engagement.destination.bytes_as_string_view().trim_whitespace().starts_with('/');
}

}
