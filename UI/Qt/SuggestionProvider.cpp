/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/AskBar.h>
#include <Epoch/CommandSuggestions.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Bookmarks.h>
#include <UI/Qt/SuggestionProvider.h>

namespace Ladybird {

SuggestionProvider::SuggestionProvider(WebView::IsPrivate is_private)
    : m_autocomplete(Application::the(), is_private)
    , m_is_private(is_private)
{
    m_autocomplete.on_autocomplete_query_complete = [this](auto query_id, auto suggestions, auto kind) {
        if (on_suggestions)
            on_suggestions(query_id, move(suggestions), kind);
    };
}

void SuggestionProvider::query(WebView::AutocompleteQueryID query_id, String query, size_t max_suggestions)
{
    if (auto rows = Epoch::command_suggestions(query, max_suggestions, m_is_private); rows.has_value()) {
        cancel();
        if (on_suggestions)
            on_suggestions(query_id, rows.release_value(), WebView::AutocompleteResultKind::Final);
        return;
    }
    if (ask_bar && ask_bar->asking()) {
        cancel();
        if (on_suggestions)
            on_suggestions(query_id, AskBar::suggestions(query, max_suggestions), WebView::AutocompleteResultKind::Final);
        return;
    }
    auto bookmarks = Application::bookmarks().suggestions_for(query, max_suggestions);
    m_autocomplete.query_autocomplete_engine(query_id, move(query), max_suggestions, move(bookmarks));
}

void SuggestionProvider::cancel()
{
    m_autocomplete.cancel_pending_query();
}

void SuggestionProvider::record_engagement(WebView::OmniboxEngagement engagement)
{
    if ((ask_bar && ask_bar->asking()) || Epoch::command_engagement(engagement))
        return;
    m_autocomplete.record_engagement(move(engagement));
}

}
