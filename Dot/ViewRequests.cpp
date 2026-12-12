/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/LiveTile.h>
#include <LibCore/Promise.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/RemoteView.h>

namespace Ladybird {

void RemoteView::set_system_visibility_state(Web::HTML::VisibilityState state)
{
    // The tab, a split pane or the view itself may request a hide. The
    // compositor still has a visible client while its tile is showing.
    if (state == Web::HTML::VisibilityState::Hidden && dot_tile_visible(*this))
        return;
    HubConnection::the().async_view_set_system_visibility_state(view_id(), state);
}

void RemoteView::take_dot_document(Function<void(Optional<Gfx::ShareableBitmap>)> callback)
{
    auto request_id = m_next_request_id++;
    m_pending_frame_snapshots.set(request_id, move(callback));
    HubConnection::the().async_dot_print_document(view_id(), request_id, url().serialize());
}

void RemoteView::take_dot_tile(Gfx::IntSize frame, Gfx::IntRect rect, Function<void(Optional<Gfx::ShareableBitmap>)> callback)
{
    auto request_id = m_next_request_id++;
    m_pending_frame_snapshots.set(request_id, move(callback));
    HubConnection::the().async_dot_take_tile(view_id(), request_id, url().serialize(), frame, rect);
}

NonnullRefPtr<Core::Promise<String>> RemoteView::request_dot_article(bool with_references)
{
    return request_page_info(with_references ? PageQuery::References : PageQuery::Article);
}

NonnullRefPtr<Core::Promise<String>> RemoteView::request_dot_page_tool(String command)
{
    return request_page_info(PageQuery::Tool, move(command));
}

NonnullRefPtr<Core::Promise<String>> RemoteView::request_page_info(PageQuery kind, String command)
{
    auto promise = Core::Promise<String>::construct();
    if (m_view_id == 0) {
        promise->reject(Error::from_errno(ECANCELED));
        return promise;
    }
    auto request_id = m_next_request_id++;
    m_pending_page_dumps.set(request_id, promise);
    switch (kind) {
    case PageQuery::Tool:
        HubConnection::the().async_dot_request_page_tool(view_id(), request_id, url().serialize(), move(command));
        break;
    case PageQuery::Article:
    case PageQuery::References:
        HubConnection::the().async_dot_request_article(view_id(), request_id, kind == PageQuery::References);
        break;
    case PageQuery::Dumps:
        HubConnection::the().async_view_request_page_dumps(view_id(), request_id);
        break;
    }
    return promise;
}

}
