/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Paper/Surface.h>
#include <WebContent/ConnectionFromClient.h>
#include <WebContent/PageClient.h>

namespace WebContent {

void ConnectionFromClient::epoch_render_document(Web::PageId page_id, Compositing::ScreenshotRequestId request_id, Web::HTML::CrossProcessId document_id, String address)
{
    if (auto client = page(page_id); client.has_value())
        Epoch::Paper::render_document(client->page(), document_id, address, request_id);
}

}
