/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/DocumentCheck.h>
#include <Epoch/Paper/Bounds.h>
#include <Epoch/Paper/Surface.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Painting/BoxViews.h>
#include <LibWeb/Painting/PaintFacts.h>
#include <LibWebCommon/Page/Screenshot.h>

namespace Epoch::Paper {

void render_document(Web::Page& page, Web::HTML::CrossProcessId expected, String const& address, Compositing::ScreenshotRequestId request_id)
{
    if (!page.has_local_traversable())
        return page.cancel_screenshot(request_id);
    auto navigable = page.local_traversable();
    auto document = navigable->active_document();
    if (!document || !document->is_fully_active() || document->id() != expected || document->serialized_url() != address || !document->body())
        return page.cancel_screenshot(request_id);

    document->update_layout(Web::DOM::UpdateLayoutReason::ProcessScreenshot);
    Web::DevicePixelRect rect;
    {
        Web::Layout::ForcedReadScope read { *document };
        auto const* root = document->layout_node(read);
        if (!root || !Web::Painting::has_committed_box(*root) || has_sensitive_fields(*document, read))
            return page.cancel_screenshot(request_id);
        auto overflow = Web::Painting::scrollable_overflow_rect(*root);
        if (!overflow.has_value())
            return page.cancel_screenshot(request_id);
        rect = page.enclosing_device_rect(*overflow);
    }
    auto size = rect.size().to_type<int>();
    // The compositor cannot capture a taller surface. Never silently truncate a document.
    if (!valid_size(size) || size.width() > Web::maximum_screenshot_dimension || size.height() > Web::maximum_screenshot_dimension)
        return page.cancel_screenshot(request_id);
    auto origin = (rect.location() - page.enclosing_device_rect(navigable->viewport_rect()).location()).to_type<int>();
    Web::HTML::PaintConfig config { .canvas_fill_rect = rect.to_type<int>() };
    navigable->render_screenshot(request_id, size, config, [](auto) { }, origin);
}

}
