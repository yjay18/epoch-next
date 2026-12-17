/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include <Epoch/BrowserTools.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QClipboard>
#include <QKeyEvent>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

void check_recent_tabs(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](StringView stage, auto condition) {
        QTimer wake;
        wake.start(20);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition())
            warnln("Recent tabs: timed out waiting for {}", stage);
        VERIFY(condition());
    };
    int requests = 0;
    LocalPages site([](StringView path) {
        auto title = path == "/bay"sv ? "Sheltered beaches"sv : path == "/port"sv ? "Old port"sv
            : path == "/ferry"sv                                                  ? "Ferry timetable"sv
                                                                                  : "Hiking routes"sv;
        return ByteString::formatted("<!doctype html><link rel=icon href=data:,><title>{}</title><h1>{}</h1>", title, title);
    });
    site.on_request = [&](StringView path, StringView) {
        if (path != "/favicon.ico"sv)
            ++requests;
    };
    auto& host = app.new_window({ site.url("/bay"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 820);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("first tab"sv, [&] { return host.view().title() == "Sheltered beaches"sv && !host.view().is_loading(); });
    auto append = [&](StringView path, QString const& label) {
        return &host.create_deferred_tab(site.url(path), BrowserWindow::TabLocation::end(), label);
    };
    auto* port = append("/port"sv, "Old port");
    auto* lighthouse = append("/lighthouse"sv, "At the lighthouse");
    auto* ferry = append("/ferry"sv, "Ferry timetable");
    append("/bike"sv, "West coast cycleway");
    append("/tide"sv, "Tide forecast");
    append("/accommodation"sv, "Places to stay by the harbour");
    auto* last = append("/walk"sv, "Hiking routes");
    host.activate_tab(3);
    until("ferry"sv, [&] { return host.current_tab() == ferry && host.view().title() == "Ferry timetable"sv && !host.view().is_loading(); });
    host.activate_tab(1);
    until("port"sv, [&] { return host.current_tab() == port && host.view().title() == "Old port"sv && !host.view().is_loading(); });
    VERIFY(requests == 3);
#if defined(AK_OS_MACOS)
    constexpr auto control = Qt::MetaModifier;
    constexpr auto control_key = Qt::Key_Meta;
#else
    constexpr auto control = Qt::ControlModifier;
    constexpr auto control_key = Qt::Key_Control;
#endif
    auto send = [&](BrowserWindow& window, QEvent::Type type, int code, Qt::KeyboardModifiers modifiers) {
        QKeyEvent key(type, code, modifiers);
        QApplication::sendEvent(&window.view(), &key);
    };
    auto step = [&](bool reverse = false) {
        send(host, QEvent::KeyPress, reverse ? Qt::Key_Backtab : Qt::Key_Tab, reverse ? (control | Qt::ShiftModifier) : control);
    };
    auto release = [&] { send(host, QEvent::KeyRelease, control_key, Qt::NoModifier); };
    auto overlay = [&] { return host.findChild<QWidget*>("epochRecentTabs"); };
    auto cursor = [&](int expected, QString const& label) {
        VERIFY(overlay());
        EXPECT_EQ(overlay()->property("epochCursor").toInt(), expected);
        EXPECT(overlay()->accessibleDescription() == label);
    };

    step();
    cursor(1, "Ferry timetable");
    EXPECT(!overlay()->isVisible());
    EXPECT_EQ(host.current_tab(), port);
    release();
    until("quick switch"sv, [&] { return host.current_tab() == ferry; });
    settle(30);
    EXPECT(!overlay());
    step();
    until("held overlay"sv, [&] { return overlay() && overlay()->isVisible(); });
    cursor(1, "Old port");
    step();
    step();
    cursor(3, "At the lighthouse");
    EXPECT_EQ(host.current_tab(), ferry);
    EXPECT_EQ(overlay()->property("epochCount").toInt(), 8);
    auto shots = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (!shots.isEmpty())
        VERIFY(overlay()->grab().save(shots + "/recent.png"));
    step(true);
    cursor(2, "Sheltered beaches");
    step(true);
    cursor(1, "Old port");
    send(host, QEvent::KeyPress, Qt::Key_Escape, control);
    release();
    settle(90);
    EXPECT(!overlay());
    EXPECT_EQ(host.current_tab(), ferry);
    EXPECT(!last->is_loaded() && !lighthouse->is_loaded());
    EXPECT_EQ(requests, 3);

    step(true);
    cursor(7, "Hiking routes");
    release();
    until("reverse switch"sv, [&] { return host.current_tab() == last && host.view().title() == "Hiking routes"sv && !host.view().is_loading(); });
    settle(35);
    EXPECT_EQ(requests, 4);
    EXPECT(!lighthouse->is_loaded());
    step();
    cursor(1, "Ferry timetable");
    host.close_tab_without_keeping_it(host.tab_index(ferry));
    settle(50);
    release();
    settle(60);
    EXPECT_EQ(host.current_tab(), last);
    EXPECT(!overlay());
    EXPECT_EQ(requests, 4);
    step();
    cursor(1, "Old port");
    host.activate_tab(0);
    release();
    settle(100);
    EXPECT_EQ(host.current_tab(), host.tab_at(0));
    EXPECT(!overlay());

    step();
    cursor(1, "Hiking routes");
    until("idle commit"sv, [&] { return host.current_tab() == last; });
    release();
    settle(50);
    EXPECT(!overlay());
    EXPECT_EQ(requests, 4);
    // Qt's offscreen integration supplies a process-local clipboard.
    QGuiApplication::clipboard()->setText("unchanged");
    send(host, QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT(QGuiApplication::clipboard()->text() == qstring_from_ak_string(site.url("/walk"sv).serialize()));
    EXPECT(handle_epoch_command(host.view(), "/next tab"sv));
    until("ordinary next tab"sv, [&] { return host.current_tab() == host.tab_at(0); });

    auto& guest = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    guest.resize(820, 680);
    guest.setAttribute(Qt::WA_DontShowOnScreen);
    guest.show();
    guest.activateWindow();
    app.set_active_window(guest);
    auto& untouched = guest.create_deferred_tab(site.url("/private"sv), BrowserWindow::TabLocation::end(), "In private");
    settle(100);
    QGuiApplication::clipboard()->setText("unchanged");
    send(guest, QEvent::KeyPress, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT(QGuiApplication::clipboard()->text() == "unchanged");
    send(guest, QEvent::KeyPress, Qt::Key_Tab, control);
    auto* private_list = guest.findChild<QWidget*>("epochRecentTabs");
    VERIFY(private_list);
    EXPECT_EQ(private_list->property("epochCount").toInt(), 2);
    EXPECT(private_list->accessibleDescription() == "In private");
    EXPECT(!overlay());
    send(guest, QEvent::KeyPress, Qt::Key_Escape, control);
    settle(100);
    EXPECT(!untouched.is_loaded());
    EXPECT_EQ(requests, 4);
    dbgln("Recent tabs: 8 entries, 3 loaded, held traversal and cancel issued 0 loads, reverse commit issued 1, deletion and focus changes cancelled, private choices separate");
}

}
