/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/WebContentPage.h>

namespace Hub {

void ConnectionFromUI::epoch_print_document(u64 view_id, u64 request_id, String address)
{
    auto allowed = [address](View* view) {
        return view && view->has_traversable() && view->is_private() == WebView::IsPrivate::No
            && !view->is_capturing_audio() && !view->is_capturing_video() && !view->input_method_state().is_sensitive
            && view->url().scheme().is_one_of("http"sv, "https"sv) && !view->url().includes_credentials()
            && address.bytes().size() <= 4096 && view->url().serialize() == address;
    };
    auto* view = find_view(view_id);
    if (!allowed(view))
        return async_view_did_take_frame_snapshot(view_id, request_id, {});

    auto document = view->traversable().active_document().id();
    auto weak = make_weak_ptr<ConnectionFromUI>();
    view->page().request_epoch_document(move(address), [weak, view_id, request_id, document, allowed = move(allowed)](Optional<Gfx::ShareableBitmap> image) {
        if (!weak)
            return;
        auto* current = find_view(view_id);
        if (!allowed(current) || current->traversable().active_document().id() != document)
            image.clear();
        weak->async_view_did_take_frame_snapshot(view_id, request_id, move(image));
    });
}

}
