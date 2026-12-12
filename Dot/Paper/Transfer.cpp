/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/NeverDestroyed.h>
#include <Dot/Paper/Bounds.h>
#include <LibCore/Timer.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

namespace {

// A full document can be large. Allow one transfer across the Hub and put no
// new state in idle views. A renderer that disappears cannot hold the slot.
struct Transfer {
    u64 ticket;
    Web::PageId page;
    Web::HTML::CrossProcessId document;
    Function<void(Optional<Gfx::ShareableBitmap>)> reply;
    NonnullRefPtr<Core::Timer> timer;
};

Optional<Transfer>& active_transfer()
{
    static NeverDestroyed<Optional<Transfer>> transfer;
    return *transfer;
}

u64 next_ticket;

}

void WebContentPage::request_dot_document(String address, Function<void(Optional<Gfx::ShareableBitmap>)> reply)
{
    auto& pending = active_transfer();
    if (pending.has_value() || !displays_tab() || !is_open())
        return reply({});
    auto ticket = ++next_ticket;
    auto id = traversable().active_document().id();
    auto timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(8), [ticket] {
        auto& current = active_transfer();
        if (current.has_value() && current->ticket == ticket) {
            auto job = current.release_value();
            job.reply({});
        }
    });
    timer->start();
    pending = Transfer { ticket, this->id(), id, move(reply), move(timer) };
    async_dot_render_document(ticket, id, move(address));
}

void WebContentPage::did_render_dot_document(u64 ticket, Optional<Gfx::ShareableBitmap> image)
{
    auto& pending = active_transfer();
    if (!pending.has_value() || pending->ticket != ticket || pending->page != id())
        return;
    auto job = pending.release_value();
    job.timer->stop();
    auto const* bitmap = image.has_value() && image->is_valid() ? image->bitmap() : nullptr;
    if (!displays_tab() || traversable().active_document().id() != job.document
        || !bitmap || bitmap->format() != Gfx::BitmapFormat::BGRA8888 || !Dot::Paper::valid_size(bitmap->size()))
        return job.reply({});
    job.reply(move(image));
}

}
