/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/DocumentCheck.h>
#include <Dot/Paper/Bounds.h>
#include <Dot/Paper/Surface.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/Layout/Viewport.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Painting/BoxViews.h>
#include <LibWeb/Painting/PaintFacts.h>

namespace Dot::Paper {

void render_document(Web::Page& page, Web::HTML::CrossProcessId expected, String const& address, Function<void(Optional<Gfx::ShareableBitmap>)> done)
{
    if (!page.has_local_traversable())
        return done({});
    auto navigable = page.local_traversable();
    auto document = navigable->active_document();
    if (!document || !document->is_fully_active() || document->id() != expected || document->serialized_url() != address || !document->body())
        return done({});

    document->update_layout(Web::DOM::UpdateLayoutReason::ProcessScreenshot);
    Web::DevicePixelRect rect;
    {
        Web::Layout::ForcedReadScope read { *document };
        auto const* root = document->layout_node(read);
        if (!root || !Web::Painting::has_committed_box(*root) || has_sensitive_fields(*document, read))
            return done({});
        auto overflow = Web::Painting::scrollable_overflow_rect(*root);
        if (!overflow.has_value())
            return done({});
        rect = page.enclosing_device_rect(*overflow);
    }
    auto size = rect.size().to_type<int>();
    if (!valid_size(size))
        return done({});
    auto target = Gfx::Bitmap::create_shareable(Gfx::BitmapFormat::BGRA8888, Gfx::AlphaType::Premultiplied, size);
    if (target.is_error())
        return done({});
    auto bitmap = target.release_value();
    // Use Ladybird's compositor with the document origin, independent of the
    // current scroll offset. Keep this image out of Downloads and the clipboard.
    auto origin = (rect.location() - page.enclosing_device_rect(navigable->viewport_rect()).location()).to_type<int>();
    Web::HTML::PaintConfig config { .canvas_fill_rect = rect.to_type<int>() };
    navigable->render_screenshot(bitmap, config, [bitmap, done = move(done)](auto result) {
        if (result != Web::Compositor::ScreenshotResult::Taken)
            return done({});
        done(bitmap->to_shareable_bitmap());
    }, origin);
}

}
