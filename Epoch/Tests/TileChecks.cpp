/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/LiveTile.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include "LocalPages.h"
#include "WindowChecks.h"
#include <QAbstractButton>
#include <QClipboard>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QTimer>

namespace Ladybird {

void check_tiles(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(40);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    size_t chart_loads = 0;
    LocalPages site([&](StringView path) {
        if (path == "/signal"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Signal</title>
            <script>localStorage.setItem('tide', 'running')</script>)HTML");
        if (path == "/details"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Details</title><input type=password>)HTML");
        if (path == "/chart"sv)
            ++chart_loads;
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Soundings</title><link rel=icon href=data:,>
        <style>
          body{margin:0;padding:52px 130px;background:#f6f3eb;color:#253342;font:15px system-ui}
          header{display:flex;align-items:baseline;gap:15px}
          h1{font:42px Georgia;letter-spacing:-.03em;margin:0}
          header span{font-size:12px;letter-spacing:.02em;color:#516370}
          article{position:absolute;left:130px;top:135px;width:400px;height:240px;background:#172c41;color:#faf7ee}
          h2{margin:22px 24px 0;font-weight:550;font-size:15px} strong{font:42px Georgia;display:block;margin:10px 24px 0}
          svg{position:absolute;bottom:32px;left:24px}
          footer{position:absolute;inset:auto 24px 14px;display:flex;justify-content:space-between;font-size:11px;color:#c3d4dc}
          i{position:absolute;right:24px;top:26px;width:10px;height:10px;border-radius:50%;background:#ffa87b}
          aside{position:absolute;left:580px;top:144px;width:235px;line-height:1.55}
          p{margin:0 0 14px;color:#546571} b{display:block;color:#253342;margin-bottom:8px}
        </style>
        <header><h1>Soundings</h1><span>Station 08 &nbsp; / &nbsp; East coast</span></header>
        <article><h2>Lisbon Bay</h2><i></i><strong>3.64 m</strong>
        <svg width="352" height="90" viewBox="0 0 352 90">
        <defs><linearGradient id="t" x1="0" x2="0" y1="0" y2="1"><stop stop-color="#75d9cf" stop-opacity=".5"/><stop offset="1" stop-color="#75d9cf" stop-opacity="0"/></linearGradient></defs>
        <path d="M0 10H352 M0 40H352 M0 70H352" fill="none" stroke="#324960"/>
        <path d="M0 68C32 80 46 12 86 13S138 66 181 68S237 14 266 12S322 59 352 72V90H0Z" fill="url(#t)"/>
        <path d="M0 68C32 80 46 12 86 13S138 66 181 68S237 14 266 12S322 59 352 72" fill="none" stroke="#92e7d9" stroke-width="2.5"/>
        <circle cx="266" cy="12" r="5" stroke="#172c41" stroke-width="3" fill="#ffb182"/></svg>
        <footer><span>00:00</span><span>06:00</span><span>12:00</span><span>18:00</span><span>24:00</span></footer>
        </article><aside><b>Tidal heights</b><p>The tide is near its evening high. Expect a steady ebb until midnight.</p>
        <p>These are sample readings from a local test page.</p></aside>
        <script>
        let moving=false, ticks=0;
        function state(){document.title=document.hidden?'Resting':moving?'Live water':'Soundings'}
        document.onvisibilitychange=state;
        function animate(){document.querySelector('strong').textContent=(3.64+.1*Math.sin(++ticks/54)).toFixed(2)+' m';
          document.querySelector('i').style.background=ticks%20>10?'#71dcbc':'#ffa87b';
          requestAnimationFrame(animate)}
        window.onstorage=event=>{if(event.key==='tide'){moving=true;state();requestAnimationFrame(animate)}};
        document.onclick=()=>document.title='Unexpected click';
        </script>)HTML");
    });
    auto& window = app.new_window({ site.url("/chart"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(1100, 780);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.set_active_window(window);
    auto& view = window.view();
    auto* tab = window.current_tab();
    until([&] { return view.title() == "Soundings"sv && !view.is_loading(); });
    auto s = view.device_pixel_ratio();
    auto frame = Gfx::IntSize { int(view.width() * s), int(view.height() * s) };
    Gfx::IntRect rect { int(130 * s), int(135 * s), int(400 * s), int(240 * s) };
    // Load completion may precede the first non-placeholder frame, especially
    // at 2x scale. Verify the chart in the normal snapshot before testing the
    // independent compositor crop path.
    bool painted = false;
    QElapsedTimer load;
    load.start();
    do {
        bool answered = false;
        view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> image) {
            auto* b = image.has_value() && image->is_valid() ? image->bitmap() : nullptr;
            painted = b && b->size() == frame && b->get_pixel(rect.x() + 3, rect.y() + 3) == Gfx::Color(0x17, 0x2c, 0x41);
            answered = true;
        });
        until([&] { return answered; });
        if (!painted)
            settle(60);
    } while (!painted && load.elapsed() < 5000);
    VERIFY(painted);
    auto crop = [&](WebContentView& target, Gfx::IntSize expected, Gfx::IntRect region, bool accepted) {
        bool done = false;
        target.take_epoch_tile(expected, region, [&](Optional<Gfx::ShareableBitmap> image) {
            auto* bitmap = image.has_value() && image->is_valid() ? image->bitmap() : nullptr;
            EXPECT((bitmap != nullptr) == accepted);
            if (bitmap) {
                EXPECT_EQ(bitmap->size(), region.size());
                EXPECT_EQ(bitmap->get_pixel(3, 3), Gfx::Color(0x17, 0x2c, 0x41));
                EXPECT_EQ(bitmap->get_pixel(bitmap->width() - 3, bitmap->height() - 3), Gfx::Color(0x17, 0x2c, 0x41));
            }
            done = true;
        });
        until([&] { return done; });
    };
    dbgln("Tile: reading {} of {} pixels from the compositor", rect.width() * rect.height(), frame.width() * frame.height());
    crop(view, frame, rect, true);
    crop(view, { frame.width() - 1, frame.height() }, rect, false);
    crop(view, frame, { -2, 0, 100, 100 }, false);
    crop(view, frame, { 1, 21, 0, 18 }, false);
    crop(view, frame, { frame.width() - 1, 0, 2, 5 }, false);
    crop(view, frame, { 0x7ffffffe, 0, 4, 17 }, false);
    crop(view, frame, { 0, 7, 0x7fffffff, 2 }, false);

    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    auto* clipboard = QApplication::clipboard();
    clipboard->setText("tile clipboard");
    auto overlay = [&] { return view.findChild<QWidget*>("epochInspector"); };
    auto tile = [&] { return window.findChild<QWidget*>("epochLiveTile"); };
    auto enter = [&] {
        EXPECT(handle_epoch_command(view, "/tile"sv));
        until([&] { return overlay() && overlay()->isVisible(); });
    };
    auto select = [&](QPointF end) {
        auto send = [&](QEvent::Type type, QPointF at) {
            QMouseEvent mouse(type, at, at, Qt::LeftButton, type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(overlay(), &mouse);
        };
        send(QEvent::MouseButtonPress, end);
        send(QEvent::MouseButtonRelease, { 130, 135 });
    };
    auto pin = [&] {
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(overlay(), &key);
    };
    enter();
    select({ 140, 136 });
    pin();
    EXPECT(overlay() && !tile());
    select({ 530, 375 });
    EXPECT(overlay()->accessibleDescription().startsWith("400 × 240 CSS px"));
    if (!path.isEmpty())
        EXPECT(overlay()->grab().save(path + "/tile-select.png"));
    pin();
    until([&] { return tile() && tile()->isVisible() && epoch_tile_frame_count_for_testing(view) > 0; });
    EXPECT(!overlay());
    EXPECT(epoch_tile_visible(view));
    EXPECT_EQ(clipboard->text(), "tile clipboard");
    EXPECT_EQ(view.title(), "Soundings"sv);
    QPointer<QWidget> floating = tile();
    auto* pause = tile()->findChild<QAbstractButton*>("epochTilePause");
    auto* visit = tile()->findChild<QAbstractButton*>("epochTileVisit");
    VERIFY(pause && visit);
    auto has_chart = [&] { return tile() && tile()->grab().toImage().pixelColor(5, 5) == QColor("#172c41"); };
    until(has_chart);
    auto available = view.screen()->availableGeometry().size() - QSize(40, 52);
    auto display_size = QSize(400, 240);
    if (available.width() < 400 || available.height() < 284)
        display_size.scale(available.width(), available.height() - 44, Qt::KeepAspectRatio);
    EXPECT_EQ(tile()->width(), display_size.width());
    EXPECT_EQ(tile()->height(), display_size.height() + 44);
    if (!path.isEmpty())
        EXPECT(tile()->grab().save(path + "/tile.png"));
    EXPECT(handle_epoch_command(view, "/tile"sv));
    settle(480);
    EXPECT(!overlay());
    EXPECT_EQ(window.findChildren<QWidget*>("epochLiveTile").size(), 1);
    auto reads = [&] { return epoch_tile_frame_count_for_testing(view); };
    auto stable = reads();
    settle(750);
    dbgln("Tile: {} extra readbacks over a static 750ms interval", reads() - stable);
    EXPECT_EQ(reads(), stable);

    auto& signal = window.new_tab_from_url(site.url("/signal"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until([&] { return signal.view().title() == "Signal"sv && view.title() == "Live water"sv; });
    EXPECT(window.current_tab() == &signal);
    EXPECT(!view.isVisible());
    EXPECT(epoch_tile_visible(view));
    auto before = tile()->grab().toImage();
    auto start = reads();
    QElapsedTimer clock;
    clock.start();
    until([&] { return reads() >= start + 5 && floating && floating->grab().toImage() != before; });
    dbgln("Tile: {} background readbacks in {}ms, {} total chart requests", reads() - start, clock.elapsed(), chart_loads);
    EXPECT(reads() - start <= static_cast<u64>(clock.elapsed() / 100) + 1);
    EXPECT_EQ(chart_loads, 1u);
    pause->click();
    until([&] { return view.title() == "Resting"sv; });
    EXPECT(!epoch_tile_visible(view));
    EXPECT(!has_chart());
    auto stopped = reads();
    settle(530);
    EXPECT_EQ(reads(), stopped);
    pause->click();
    until([&] { return view.title() == "Live water"sv && reads() > stopped + 1 && has_chart(); });
    tile()->showMinimized();
    until([&] { return !epoch_tile_visible(view); });
    stopped = reads();
    settle(350);
    EXPECT_EQ(reads(), stopped);
    tile()->showNormal();
    until([&] { return epoch_tile_visible(view) && has_chart(); });
    visit->click();
    until([&] { return window.current_tab() == tab && view.isVisible(); });
    EXPECT_EQ(chart_loads, 1u);
    window.resize(1150, 780);
    until([&] { return !epoch_tile_visible(view); });
    settle(300);
    EXPECT(!floating);
    enter();
    select({ 530, 375 });
    pin();
    until([&] { return epoch_tile_visible(view) && has_chart(); });
    floating = tile();
    auto details = site.url("/details"sv);
    view.load_from_user_input(details);
    until([&] { return view.url() == details && !view.is_loading() && view.title() == "Details"sv; });
    settle(260);
    EXPECT(!floating && !epoch_tile_visible(view));
    enter();
    select({ 530, 375 });
    pin();
    settle(400);
    EXPECT(!overlay() && !tile());
    auto& other = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    other.resize(1100, 780);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    until([&] { return other.view().title() == "Soundings"sv && !other.view().is_loading(); });
    settle(150);
    (void)handle_epoch_command(other.view(), "/tile"sv);
    EXPECT(!other.findChild<QWidget*>("epochInspector"));
    crop(other.view(), frame, rect, false);
    EXPECT_EQ(chart_loads, 1u);
    EXPECT_EQ(clipboard->text(), "tile clipboard");
    dbgln("Tile: close on navigation and resize, sensitive form and private checks complete");
    other.close();
    window.close();
    settle(100);
}

}
