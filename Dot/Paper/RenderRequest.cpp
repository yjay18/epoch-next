/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Paper/Surface.h>
#include <WebContent/ConnectionFromClient.h>
#include <WebContent/PageClient.h>

namespace WebContent {

void ConnectionFromClient::dot_render_document(Web::PageId page_id, u64 ticket, Web::HTML::CrossProcessId document_id, String address)
{
    auto client = page(page_id);
    if (!client.has_value())
        return async_did_render_dot_document(page_id, ticket, {});
    Dot::Paper::render_document(client->page(), document_id, address, [weak = make_weak_ptr<ConnectionFromClient>(), page_id, ticket](Optional<Gfx::ShareableBitmap> image) {
        if (weak && weak->page(page_id).has_value())
            weak->async_did_render_dot_document(page_id, ticket, move(image));
    });
}

}
