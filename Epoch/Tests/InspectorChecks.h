/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "LocalPages.h"
#include <QClipboard>

namespace Ladybird {

static void check_inspector(Application& app, BrowserWindow& previous)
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
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(4800);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    LocalPages site([](StringView) {
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Material study</title><link rel=icon href=data:,>
        <style>
          body{margin:0;background:#fff;color:#212934;font:15px system-ui}
          main{display:grid;grid-template-columns:repeat(3,1fr);margin:120px 10%;gap:0}
          header{grid-column:span 3;margin-bottom:26px;display:flex;align-items:baseline;justify-content:space-between}
          h1{font:48px Georgia;letter-spacing:-.03em;margin:0}
          small{font-size:11px;letter-spacing:.13em}
          section{display:flex;align-items:end;box-sizing:border-box;padding:20px;height:340px;color:white}
          #a{background:#212934}#b{background:#89a796;color:#132729}#c{background:#f9ad58;color:#5a2712}
        </style>
        <main><header><h1>Tidal archive</h1><small>COLOUR NOTES &nbsp; / &nbsp; 01</small></header>
        <section id=a>Deep water</section><section id=b>Samphire</section><section id=c>Apricot</section></main>
        <script>document.addEventListener("click",()=>document.title="Unexpected click");</script>)HTML");
    });
    auto& host = app.new_window({ site.url("/study"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 820);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    app.set_active_window(host);
    auto& view = host.view();
    until([&] { return view.title() == "Material study"sv && !view.is_loading(); });
    settle(220);
    auto overlay = [&] { return view.findChild<QWidget*>("epochInspector"); };
    auto enter = [&](StringView tool) {
        EXPECT(handle_epoch_command(view, tool));
        until([&] { return overlay() && overlay()->isVisible(); });
        return overlay();
    };
    auto key = [](QWidget& target, Qt::Key code) {
        QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease, code, Qt::NoModifier);
        QApplication::sendEvent(&target, &down);
        QApplication::sendEvent(&target, &up);
    };
    auto mouse = [](QWidget& target, QEvent::Type type, QPointF p) {
        auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        auto pressed = type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton;
        QMouseEvent event(type, p, p, button, pressed, Qt::NoModifier);
        QApplication::sendEvent(&target, &event);
    };
    auto* clipboard = QApplication::clipboard(); // QOffscreenClipboard is local to this process.
    clipboard->setText("test baseline");
    dbgln("Inspector: sampling the rendered frame and comparing two pixels");
    auto* color = enter("/eyedropper"sv);
    struct Paints final : QObject {
        int area { 0 };
        bool eventFilter(QObject*, QEvent* e) override
        {
            if (e->type() == QEvent::Paint) {
                int pixels = 0;
                for (auto r : static_cast<QPaintEvent*>(e)->region())
                    pixels += r.width() * r.height();
                if (!area || pixels < area)
                    area = pixels;
            }
            return false;
        }
    } paints;
    settle(80);
    color->installEventFilter(&paints);
    mouse(*color, QEvent::MouseMove, { 55., 50. });
    settle(65);
    mouse(*color, QEvent::MouseMove, { 56., 50. });
    settle(65);
    color->removeEventFilter(&paints);
    dbgln("Eyedropper painted {} of {} pixels on a one-pixel move", paints.area, color->width() * color->height());
    EXPECT(paints.area > 0 && paints.area < color->width() * color->height() / 3);
    EXPECT(color->accessibleDescription().contains("#FFFFFF"));
    key(*color, Qt::Key_Space);
    mouse(*color, QEvent::MouseMove, { 240., 295. });
    EXPECT(color->accessibleDescription().contains("#212934"));
    EXPECT(color->accessibleDescription().contains("AAA"));
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (!path.isEmpty())
        EXPECT(color->grab().save(path + "/eyedropper.png"));
    key(*color, Qt::Key_Tab);
    EXPECT(color->accessibleDescription().startsWith("rgb(33 41 52)"));
    EXPECT(clipboard->text() == "test baseline");
    key(*color, Qt::Key_Right);
    key(*color, Qt::Key_Return);
    settle(60);
    EXPECT(clipboard->text() == "rgb(33 41 52)");
    EXPECT(!overlay());
    color = enter("/eyedropper"sv);
    mouse(*color, QEvent::MouseButtonPress, { 620., 370. });
    mouse(*color, QEvent::MouseButtonRelease, { 620., 370. });
    settle(40);
    EXPECT(clipboard->text() == "#89A796");
    EXPECT_EQ(view.title(), "Material study"sv);
    dbgln("Inspector: pointer and keyboard measurement without a clipboard write until Return");
    auto* ruler = enter("/ruler"sv);
    mouse(*ruler, QEvent::MouseButtonPress, { 440., 540. });
    mouse(*ruler, QEvent::MouseMove, { 120., 200. });
    mouse(*ruler, QEvent::MouseButtonRelease, { 120., 200. });
    EXPECT(ruler->accessibleDescription().startsWith("320 × 340 CSS px"));
    EXPECT_EQ(ruler->cursor().shape(), Qt::CrossCursor);
    EXPECT(clipboard->text() == "#89A796");
    if (!path.isEmpty())
        EXPECT(ruler->grab().save(path + "/ruler.png"));
    key(*ruler, Qt::Key_Return);
    settle(40);
    EXPECT(clipboard->text() == "width: 320px; height: 340px;");
    EXPECT(!overlay());
    view.zoom_in();
    until([&] { return view.zoom_level() > 1.; });
    settle(220);
    ruler = enter("/ruler"sv);
    auto step = qRound(view.zoom_level() * 100.);
    mouse(*ruler, QEvent::MouseButtonPress, { 80., 220. });
    mouse(*ruler, QEvent::MouseButtonRelease, { 80. + step, 220. + step * 2 });
    EXPECT(ruler->accessibleDescription().startsWith("100 × 200 CSS px"));
    key(*ruler, Qt::Key_Escape);
    settle(80);
    EXPECT(!overlay());
    EXPECT(clipboard->text() == "width: 320px; height: 340px;");
    view.reset_zoom();
    until([&] { return view.zoom_level() == 1.; });
    settle(200);
    enter("/eyedropper"sv);
    host.resize(1000, 725);
    settle(100);
    EXPECT(!overlay());
    enter("/ruler"sv);
    host.new_tab_from_url(site.url("/other"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    settle(150);
    EXPECT(!overlay());
    EXPECT(clipboard->text() == "width: 320px; height: 340px;");
    host.activate_tab(0);
    settle(220);
    EXPECT(handle_epoch_command(view, "/screenshot"sv));
    auto picker = [&] { return view.findChild<QWidget*>("LadybirdScreenshotSelection"); };
    until([&] { return picker() && picker()->isVisible(); });
    key(*picker(), Qt::Key_Escape);
    settle(80);
    EXPECT(!picker());
    EXPECT_EQ(view.title(), "Material study"sv);
    clipboard->clear();
    app.set_active_window(previous);
    delete &host;
}

}
