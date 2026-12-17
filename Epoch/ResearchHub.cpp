/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/ResearchRequest.h>
#include <Hub/ConnectionFromUI.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Promise.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

namespace Hub {

void ConnectionFromUI::epoch_research_fetch(u64 web_ui_id, u64 id, String address)
{
    auto target = [web_ui_id]() -> View* {
        auto* document = WebView::ApplicationWebUI::find(web_ui_id);
        if (!document)
            return nullptr;
        auto owner = document->owning_view_id();
        auto* view = owner.has_value() ? find_view(*owner) : nullptr;
        if (!view || view->is_private() == WebView::IsPrivate::Yes || !view->has_traversable()
            || view->url().scheme() != "about"sv || view->url().serialize_path() != "research"sv)
            return nullptr;
        return view;
    };
    auto url = Epoch::research_address(address);
    if (!url.has_value() || !target() || m_requests.contains(id)) {
        async_request_finished(id, true, {}, {}, {});
        return;
    }
    auto weak = make_weak_ptr<ConnectionFromUI>();
    auto done = [weak, id, target](Optional<u32> code, ByteString body) {
        if (!weak || !weak->m_requests.contains(id))
            return;
        if (!target())
            body = {};
        bool failed = body.is_empty();
        weak->async_request_finished(id, failed, code, {}, move(body));
        Core::deferred_invoke([weak, id] {
            if (weak)
                weak->stop_request(id);
        });
    };
    auto request = Epoch::read_research_source(*url, [weak, id, target, done](Optional<u32> status, ByteString source) {
        if (!weak || !weak->m_requests.contains(id))
            return;
        auto* view = target();
        if (!view || source.is_empty())
            return done(status, {});
        // Only the owning Research renderer tokenizes bytes from the network.
        // No live page load or script gets a copy of the input.
        auto parsed = view->request_internal_page_info(WebView::PageInfoType::EpochSource, move(source));
        parsed->when_resolved([done, status](String& text) {
            done(status, text.bytes().size() <= MiB ? text.to_byte_string() : ByteString {});
        });
        parsed->when_rejected([done](Error const&) { done({}, {}); });
    });
    if (!request) {
        async_request_finished(id, true, {}, {}, {});
        return;
    }
    m_requests.set(id, request.release_nonnull());
}

}
