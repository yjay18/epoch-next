/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NeverDestroyed.h>
#include <Epoch/Paper/Bounds.h>
#include <LibCore/Timer.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibWebView/Application.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

namespace {

// A full document can be large. Allow one transfer across the Hub and put no
// new state in idle views. A renderer that disappears cannot hold the slot.
struct Transfer {
    Compositing::ScreenshotRequestId request_id;
    Function<void(Optional<Gfx::ShareableBitmap>)> reply;
    NonnullRefPtr<Core::Timer> timer;
};

Optional<Transfer>& active_transfer()
{
    static NeverDestroyed<Optional<Transfer>> transfer;
    return *transfer;
}

}

void WebContentPage::request_epoch_document(String address, Function<void(Optional<Gfx::ShareableBitmap>)> reply)
{
    auto& pending = active_transfer();
    if (pending.has_value() || !is_open() || !has_traversable() || !displays_tab())
        return reply({});
    auto id = traversable().active_document().id();
    auto request_id = Application::the().request_screenshot(*this, [page = NonnullRefPtr<WebContentPage>(*this), id](Optional<Gfx::ShareableBitmap> image) {
        auto job = active_transfer().release_value();
        job.timer->stop();
        auto const* bitmap = image.has_value() && image->is_valid() ? image->bitmap() : nullptr;
        if (!page->is_open() || !page->has_traversable() || !page->displays_tab() || page->traversable().active_document().id() != id
            || !bitmap || bitmap->format() != Gfx::BitmapFormat::BGRA8888 || !Epoch::Paper::valid_size(bitmap->size()))
            return job.reply({});
        job.reply(move(image));
    });
    auto timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(8), [request_id] {
        if (!active_transfer().has_value() || active_transfer()->request_id != request_id)
            return;
        Application::the().cancel_screenshot(request_id);
        auto job = active_transfer().release_value();
        job.reply({});
    });
    timer->start();
    pending = Transfer { request_id, move(reply), move(timer) };
    async_epoch_render_document(request_id, id, move(address));
}

}
