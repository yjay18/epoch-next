/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebCommon/HTML/MuteState.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>

namespace Epoch {

// A playback selector is never a request to start a device or to resume a
// suspended tab. Bind analysis to the displayed top-level playback group.
inline RefPtr<WebView::WebContentPage> playback_source(WebView::ViewImplementation* view, bool stopping = false)
{
    if (!view || !view->has_traversable() || view->is_private() == WebView::IsPrivate::Yes)
        return {};
    if (!stopping && (!view->is_playing_audio() || view->is_capturing_audio() || view->is_capturing_video()
                         || view->page_mute_state() != Web::HTML::MuteState::Unmuted
                         || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials()))
        return {};
    auto page = view->traversable().display_page();
    if (!page || !page->routed_connection() || page->client().is_private() == WebView::IsPrivate::Yes)
        return {};
    return page;
}

}
