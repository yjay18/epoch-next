/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibWebView/Application.h>
#include <LibWebView/WebContentPage.h>

namespace Hub {

void ConnectionFromUI::epoch_take_tile(u64 view_id, u64 request_id, String address, Gfx::IntSize frame, Gfx::IntRect rect)
{
    auto allowed = [address = move(address)](auto* view) {
        return view && view->has_traversable() && view->is_private() == WebView::IsPrivate::No
            && !view->is_capturing_audio() && !view->is_capturing_video() && !view->input_method_state().is_sensitive
            && view->url().scheme().is_one_of("http"sv, "https"sv) && !view->url().includes_credentials()
            && address.bytes().size() <= 4096 && view->url().serialize() == address;
    };
    auto* view = find_view(view_id);
    if (!allowed(view)) {
        async_view_did_take_frame_snapshot(view_id, request_id, {});
        return;
    }
    auto context = view->page().compositor_context_id();
    auto weak = make_weak_ptr<ConnectionFromUI>();
    WebView::Application::the().take_frame_snapshot(context, [weak, view_id, request_id, context, allowed = move(allowed)](Optional<Gfx::ShareableBitmap> snapshot) {
        if (!weak)
            return;
        auto* current = find_view(view_id);
        if (!allowed(current) || current->page().compositor_context_id() != context)
            snapshot.clear();
        weak->async_view_did_take_frame_snapshot(view_id, request_id, move(snapshot));
    }, rect, frame);
}

}
