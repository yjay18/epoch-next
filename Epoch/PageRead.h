/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch {

// Keep only the identity of the page that was on screen at request time.
// The same view, URL and renderer process can all survive a reload.
struct PageRead {
    explicit PageRead(WebView::ViewImplementation const& view)
        : view_id(view.view_id())
        , privacy(view.is_private())
        , url(view.url())
        , document(view.traversable().active_document().id())
    {
    }

    bool matches(WebView::ViewImplementation const* view) const
    {
        return view && view->view_id() == view_id && view->is_private() == privacy
            && view->has_traversable() && view->traversable().active_document().id() == document
            && view->url() == url;
    }

    u64 view_id;
    WebView::IsPrivate privacy;
    URL::URL url;
    Web::HTML::CrossProcessId document;
};

}
