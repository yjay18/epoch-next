/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibCore/Promise.h>
#include <LibWebCommon/WebView/PageInfo.h>

namespace Hub {

void ConnectionFromUI::dot_request_outline(u64 view_id, u64 request_id, String expected_url, String command)
{
    auto* view = find_view(view_id);
    if (!view || !view->has_traversable() || view->is_private() == WebView::IsPrivate::Yes
        || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials()
        || view->url().serialize() != expected_url || expected_url.bytes().size() > 4096 || command.bytes().size() > 16 * KiB) {
        async_view_page_dumps(view_id, request_id, {});
        return;
    }
    auto weak = make_weak_ptr<ConnectionFromUI>();
    auto promise = view->request_internal_page_info(WebView::PageInfoType::DotOutline, command.to_byte_string());
    promise->when_resolved([weak, view_id, request_id, url = view->url()](String& result) {
        if (!weak)
            return;
        auto* current = find_view(view_id);
        if (current && current->url() == url && result.bytes().size() <= 192 * KiB)
            weak->async_view_page_dumps(view_id, request_id, result);
        else
            weak->async_view_page_dumps(view_id, request_id, {});
    });
    promise->when_rejected([weak, view_id, request_id](Error const&) {
        if (weak)
            weak->async_view_page_dumps(view_id, request_id, {});
    });
}

}
