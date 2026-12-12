/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#include "AdditionalChecks.h"
#include "LocalPages.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <Dot/BrowserTools.h>
#include <Dot/Dot.h>
#include <Dot/Highlights/Menu.h>
#include <LibWebView/ContextMenuRequest.h>
#include <QClipboard>
#include <QMenu>
#include <UI/Qt/Application.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {
namespace {

QAction* find_highlight_action(QMenu& menu, QString const& label)
{
    for (auto* action : menu.actions()) {
        if (action->isVisible() && action->text() == label)
            return action;
    }
    return nullptr;
}

// Count coloured pixels on two otherwise monochrome lines of real text.
// The browser's text-fragment indication uses its system mark colour.
QPoint painted_passages(WebContentView& view)
{
    QPoint pixels;
    bool ready = false;
    view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
        ready = true;
        if (!frame.has_value() || !frame->is_valid())
            return;
        auto& bit = *frame->bitmap();
        auto scale = view.device_pixel_ratio();
        for (auto y : { 124, 188 }) {
            auto& count = y == 124 ? pixels.rx() : pixels.ry();
            for (int j = qRound(scale * y); j < qRound(scale * (y + 40)); ++j) {
                for (int i = qRound(scale * 102); i < qRound(scale * 341); ++i) {
                    if (j >= bit.height() || i >= bit.width())
                        continue;
                    auto c = bit.get_pixel(i, j);
                    if (qAbs(c.red() - c.blue()) > 44 || qAbs(c.green() - c.blue()) > 44)
                        ++count;
                }
            }
        }
    });
    WindowTest::until("text-fragment surface"sv, [&] { return ready; });
    return pixels;
}

}

void check_source_highlights(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        ++loads;
        auto html = ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Harbour log</title><link rel=icon href=data:,>
        <style>
        body { margin: 0; background:white; color:#222; font:22px/40px Menlo,monospace }
        body>*{position:absolute;left:48px;margin:0} header{top:48px;font:700 29px system-ui}
        #one{top:124px}#two{top:188px} button{top:280px;font:16px system-ui;padding:9px 16px}
        input{top:360px}small{top:96px;font:12px system-ui;letter-spacing:1px}
        </style>
        <header>Along the harbour</header><small>FRIDAY   /   FIELD NOTES</small>
        <p id=one>Then the tide came in very quickly.</p>
        <p id=two>Then the  tide <span>came</span> in slowly over the stones.</p>
        <button id=choose>Select the second passage</button>
        <script>
        const line = document.getElementById('two');
        document.getElementById('choose').onclick = () => {
            const range = document.createRange();
            range.setStart(line.firstChild,5); range.setEnd(line.lastChild,3);
            window.getSelection().removeAllRanges();window.getSelection().addRange(range);
            document.title='Choose the tide';
        };
        onload=()=>{
            new MutationObserver(()=>document.title='Unexpected edit').observe(document.body,{subtree:true,childList:true,attributes:true,characterData:true});
            setInterval(()=>{if(CSS.highlights.size || document.querySelector('mark'))document.title='Public highlight';},50);
        };
        </script>)HTML");
        if (path == "/restricted"sv)
            return ByteString::formatted("{}<input type=password>", html);
        return html;
    });
    auto page = site.url("/harbour"sv);
    auto open = [&](WebView::IsPrivate privacy) -> BrowserWindow& {
        auto& host = app.new_window({ page }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(920, 615);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("harbour document"sv, [&] { return host.view().title() == "Harbour log"sv && !host.view().is_loading(); });
        settle(225);
        return host;
    };
    auto& host = open(WebView::IsPrivate::No);
    auto& view = host.view();
    auto count = [&]() -> size_t {
        JsonObject query;
        query.set("private"sv, false);
        query.set("url"sv, view.url().serialize());
        auto reply = Dot::answer("highlights:plan"sv, move(query));
        VERIFY(reply.has_value() && reply->is_object());
        return reply->as_object().get_array("marks"sv).value().size();
    };
    auto choose = [&] {
        view.setFocus();
        click(view, QPointF { 110, 302 });
        until("live cross-element selection"sv, [&] { return view.title() == "Choose the tide"sv; });
        settle(110);
    };
    auto context = [&](QString const& name, bool check_link = false) {
        auto point = QPointF { 174, 207 };
        auto global = view.mapToGlobal(point);
        QTimer poll;
        QElapsedTimer opened;
        opened.start();
        bool found = false;
        bool sent = false;
        QObject::connect(&poll, &QTimer::timeout, &view, [&] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu)
                return;
            auto* action = find_highlight_action(*menu, name);
            auto* copy = find_highlight_action(*menu, "Copy Link to Highlight");
            if (!action || (check_link && (!copy || !copy->isEnabled()))) {
                if (opened.elapsed() > 2700) {
                    for (auto* item : menu->actions())
                        dbgln("Context item {} visible {} enabled {}", item->text().toStdString().c_str(), item->isVisible(), item->isEnabled());
                    poll.stop();
                    menu->close();
                }
                return;
            }
            poll.stop();
            if (check_link) {
                copy->trigger();
                auto link = QApplication::clipboard()->text();
                EXPECT(link.contains(":~:text="));
                EXPECT(link.startsWith("http://127.0.0.1:"));
                EXPECT(find_highlight_action(*menu, "Save highlight in Reader"));
            }
            menu->close();
            found = true;
            action->trigger();
            sent = true;
        });
        poll.start(20);
        QMouseEvent down(QEvent::MouseButtonPress, point, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, point, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &up);
        until("native passage menu"sv, [&] { return sent || !poll.isActive(); }, 5200);
        VERIFY(found);
    };
    auto expect_highlight = [&] {
        QElapsedTimer elapsed;
        elapsed.start();
        QPoint samples;
        do {
            settle(35);
            samples = painted_passages(view);
        } while (samples.y() < 1400 && elapsed.elapsed() < 3200);
        dbgln("Highlight painted after {} ms, first line {} pixels, second line {} pixels", elapsed.elapsed(), samples.x(), samples.y());
        EXPECT_EQ(samples.x(), 0);
        EXPECT(samples.y() >= 1400);
    };
    auto saved = [&] {
        choose();
        context("Highlight", true);
        until("one persisted fingerprint"sv, [&] { return count() == 1; });
        click(view, QPointF { 580, 412 });
        expect_highlight();
        EXPECT(view.title() == "Choose the tide"sv);
    };
    auto reload = [&] {
        int initial = loads;
        view.reload();
        until("reloaded article"sv, [&] { return loads > initial && !view.is_loading() && view.title() == "Harbour log"sv; });
        expect_highlight();
        EXPECT(view.title() == "Harbour log"sv);
    };
    EXPECT(count() == 0);
    EXPECT(painted_passages(view).isNull());
    saved();
    reload();
    save_test_window(host, "source-highlight");
    context("Remove highlight");
    until("individual removal"sv, [&] { return count() == 0; });
    click(view, QPointF { 580, 412 });
    settle(220);
    EXPECT(painted_passages(view).isNull());
    saved();
    reload();

    auto& guest = open(WebView::IsPrivate::Yes);
    EXPECT(painted_passages(guest.view()).isNull());
    auto menu_has = [&](WebContentView& source, bool editable, StringView label) {
        WebView::ContextMenuRequest request;
        request.selected_text = "the tide came in"_string;
        request.is_editable = editable;
        QMenu menu;
        add_dot_page_actions(menu, source, request);
        return find_highlight_action(menu, QString::fromUtf8(label.characters_without_null_termination(), label.length())) != nullptr;
    };
    EXPECT(!menu_has(guest.view(), false, "Highlight"sv));
    EXPECT(!menu_has(view, true, "Highlight"sv));
    delete &guest;
    host.activateWindow();
    app.set_active_window(host);
    auto& mirror = open(WebView::IsPrivate::No);
    EXPECT(painted_passages(mirror.view()).y() >= 1400);
    dot_clear_highlights(UnixDateTime::from_milliseconds_since_epoch(0));
    settle(280);
    EXPECT(painted_passages(mirror.view()).isNull());
    EXPECT(count() == 0 && painted_passages(view).isNull());
    delete &mirror;
    host.activateWindow();
    app.set_active_window(host);
    settle(120);

    auto restricted = site.url("/restricted"sv);
    host.current_tab()->navigate(restricted);
    until("sensitive source"sv, [&] { return view.url() == restricted && !view.is_loading(); });
    settle(240);
    choose();
    context("Highlight");
    settle(250);
    EXPECT_EQ(count(), 0u);
    EXPECT_EQ(loads, 6);
    dbgln("Right-click, text-fragment link, cross-node highlight, reload, removal, private window, history clear and sensitive field all exercised.");
    delete &host;
    settle(90);
}

}
