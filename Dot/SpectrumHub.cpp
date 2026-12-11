/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/SpectrumSource.h>
#include <Hub/ConnectionFromUI.h>

namespace Hub {

void ConnectionFromUI::dot_request_spectrum(u64 view_id, u64 session, u64 request_id, bool stop)
{
    auto page = Dot::playback_source(find_view(view_id), stop);
    if (!page || !session) {
        if (!stop)
            async_dot_spectrum(request_id, {});
        return;
    }
    if (stop) {
        page->client().request_dot_spectrum(page->id(), session, true, nullptr);
        return;
    }
    page->client().request_dot_spectrum(page->id(), session, false,
        [weak_this = make_weak_ptr<ConnectionFromUI>(), view_id, request_id, page_id = page->id()](ByteString levels) {
            if (!weak_this)
                return;
            auto current = Dot::playback_source(find_view(view_id));
            if (!current || current->id() != page_id || levels.length() != 72)
                levels = {};
            weak_this->async_dot_spectrum(request_id, move(levels));
        });
}

}
