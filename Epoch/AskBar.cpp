/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/AskBar.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CommandSuggestions.h>
#include <Epoch/Epoch.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebView/URL.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

static BrowserWindow* regular_window(LocationEdit& edit)
{
    auto* host = qobject_cast<BrowserWindow*>(edit.window());
    if (!host || host->is_private() != WebView::IsPrivate::No || !host->current_tab() || &host->current_tab()->location_edit() != &edit)
        return nullptr;
    return host;
}

void AskBar::begin(LocationEdit& edit)
{
    if (!regular_window(edit)) {
        m_enabled = false;
        m_asking = false;
        return;
    }
    auto mode = Epoch::answer("chat:barMode"sv);
    if (!mode.has_value() || !mode->is_object() || !mode->as_object().get_bool("ok"sv).value_or(false))
        return;
    m_enabled = mode->as_object().get_bool("enabled"sv).value_or(false);
    m_asking = m_enabled && mode->as_object().get_bool("ask"sv).value_or(false);
}

bool AskBar::toggle(LocationEdit& edit)
{
    auto* window = regular_window(edit);
    if (!window || !m_enabled)
        return false;
    JsonObject data;
    data.set("ask"sv, !m_asking);
    auto mode = Epoch::answer("chat:setBarMode"sv, move(data));
    if (!mode.has_value() || !mode->is_object() || !mode->as_object().get_bool("ok"sv).value_or(false)) {
        show_epoch_notice(window->view(), "Couldn’t change modes. Check your Chat settings.");
        return false;
    }
    m_asking = mode->as_object().get_bool("ask"sv).value();
    return true;
}

bool AskBar::is_question(StringView text)
{
    text = text.trim_whitespace();
    if (text.starts_with('/')) {
        if (Epoch::resolve_bar_input(text).has_value())
            return false;
        // Ask mode is regular-window only. Personal dashboard shortcuts
        // bypass the shared, profile-blind omnibox resolver.
        auto rows = Epoch::command_suggestions(MUST(String::from_utf8(text)), 1, WebView::IsPrivate::No);
        if (rows.has_value() && !rows->is_empty() && rows->first().is_verbatim)
            return false;
    }
    // In particular, "Question: ..." is prose even if a URL parser can
    // see a scheme. Navigation is reserved for unambiguous addresses.
    if (text.find_any_of(" \n\r\t"sv).has_value())
        return true;
    auto input = WebView::classify_user_input_ignoring_local_files(text);
    if (input.classification != WebView::UserInputClassification::InternalURL || !input.url.has_value())
        return true;
    return input.url->includes_credentials() || !input.url->scheme().is_one_of("http"sv, "https"sv, "about"sv, "file"sv);
}

Vector<WebView::AutocompleteSuggestion> AskBar::suggestions(String const& query, size_t limit)
{
    Vector<WebView::AutocompleteSuggestion> rows;
    auto text = query.bytes_as_string_view().trim_whitespace();
    if (!limit || text.is_empty() || !is_question(text))
        return rows;
    rows.append(WebView::AutocompleteSuggestion {
        .source = WebView::AutocompleteSuggestionSource::LiteralURL,
        .text = query,
        .title = "Review question in Chat"_string,
        .subtitle = "Ask"_string,
        .favicon_png = {},
        .highlight_input = {},
        .relevance = 1100,
        .is_verbatim = true,
        .can_be_automatically_selected = true,
    });
    return rows;
}

bool AskBar::commit(LocationEdit& edit, String const& input) const
{
    if (!m_asking)
        return false;
    auto text = input.bytes_as_string_view().trim_whitespace();
    if (text.starts_with('/') && WebView::classify_user_input(text).classification == WebView::UserInputClassification::InternalURL)
        return false;
    if (!is_question(text))
        return false;

    // Consume every question even if the tab, account or mode has changed.
    auto* window = regular_window(edit);
    if (!window || text.is_empty())
        return true;
    JsonObject data;
    data.set("text"sv, input);
    auto result = Epoch::answer("chat:barDraft"sv, move(data));
    auto ticket = result.has_value() && result->is_object() ? result->as_object().get_string("ticket"sv) : OptionalNone {};
    if (!ticket.has_value()) {
        auto error = result.has_value() && result->is_object() ? result->as_object().get_string("message"sv) : OptionalNone {};
        show_epoch_notice(window->view(), qstring_from_ak_string(error.value_or("Couldn’t open this question. Check your Chat settings."_string)));
        return true;
    }
    auto url = URL::Parser::basic_parse(MUST(String::formatted("about:chat#draft={}", *ticket)));
    edit.clearFocus();
    if (url.has_value())
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    return true;
}

}
