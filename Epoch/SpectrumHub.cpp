/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/MediaClock.h>
#include <Epoch/SpectrumSource.h>
#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibWebView/Application.h>

namespace Hub {

void ConnectionFromUI::epoch_set_volume(u64 view_id, u8 percent)
{
    if (auto* view = find_view(view_id))
        view->set_epoch_volume(percent);
}

void ConnectionFromUI::epoch_request_spectrum(u64 view_id, u64 session, u64 request_id, bool stop, bool with_clock)
{
    auto page = Epoch::playback_source(find_view(view_id), stop);
    if (!page || !session) {
        if (!stop)
            async_epoch_spectrum(request_id, {}, {});
        return;
    }
    if (stop) {
        page->client().request_epoch_spectrum(page->id(), session, true, nullptr);
        return;
    }
    page->client().request_epoch_spectrum(page->id(), session, false,
        [weak_this = make_weak_ptr<ConnectionFromUI>(), view_id, request_id, with_clock, page_id = page->id()](ByteString levels) {
            if (!weak_this)
                return;
            auto current = Epoch::playback_source(find_view(view_id));
            if (!current || current->id() != page_id || levels.length() != 72)
                levels = {};
            Optional<u64> position;
            if (with_clock && !levels.is_empty())
                position = Epoch::playback_position_ms(WebView::Application::the().media_session_coordinator(), view_id, MonotonicTime::now());
            weak_this->async_epoch_spectrum(request_id, move(levels), position);
        });
}

}
