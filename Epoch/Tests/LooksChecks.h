/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "WindowShot.h"
#include <Epoch/Looks.h>
#include <Epoch/LooksBridge.h>
#include <QAction>
#include <UI/Qt/Theme.h>

namespace Ladybird {

static void check_looks(Application& app, URL::URL const& base)
{
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& host = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1280, 922);
    host.show();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    loop.spin_until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
    QWidget private_frame;
    Theme::mark_private_window(private_frame);
    auto violet = Theme::chrome(private_frame).toolbar;
    auto original = Theme::chrome(host).toolbar;
    bool was_dark = Theme::is_dark();
    auto* action = host.findChild<QAction*>("epochOpenTools");
    VERIFY(action);
    auto icon_key = action->icon().cacheKey();
    EXPECT(!Epoch::look_colors(was_dark));

    auto write = [&](StringView method) {
        auto snapshot = Epoch::answer("looks:get"sv);
        VERIFY(snapshot.has_value() && snapshot->is_object());
        JsonObject data;
        data.set("revision"sv, snapshot->as_object().get_string("revision"sv).value());
        data.set("id"sv, "ink"_string);
        data.set("mode"sv, "dark"_string);
        JsonObject adjust;
        adjust.set("strength"sv, 0);
        data.set("adjust"sv, move(adjust));
        JsonObject request;
        request.set("method"sv, MUST(String::from_utf8(method)));
        request.set("data"sv, move(data));
        bool received = false;
        Epoch::LooksBridge bridge(false, [] { return true; }, [&](String const& name, JsonValue const& payload) {
            if (name != "epoch:reply"sv)
                return;
            received = true;
            EXPECT(payload.as_object().get_bool("ok"sv).value_or(false));
            EXPECT(payload.as_object().get_object("result"sv)->get_bool("ok"sv).value_or(false)); }, Epoch::refresh_look);
        bridge.receive("epoch:call"sv, move(request));
        EXPECT(received);
        settle(120);
    };

    auto destination = URL::Parser::basic_parse("about:looks"sv).value();
    host.new_tab_from_url(destination, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    loop.spin_until([&] { return host.view().url() == destination && !host.view().is_loading(); });
    // Optional real input pass against the fixed 1280px offscreen layout.
    // The regular test below also supports different font and DPI settings.
    if (qEnvironmentVariableIsSet("EPOCH_LOOK_CLICK_TEST")) {
        settle(950);
        save_test_window(host, "looks-native-before");
        auto click = [&](int x, int y) {
            QPointF at(x + (host.view().width() - 1280) / 2, y);
            auto& view = host.view();
            QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&view, &down);
            QApplication::sendEvent(&view, &up);
            settle(220);
        };
        click(238, 412);  // Ink
        click(1086, 463); // Dark
        EXPECT_EQ(Theme::chrome(host).toolbar.rgba(), original.rgba());
        click(1078, 702); // Apply
        settle(450);
    } else {
        write("looks:apply"sv);
    }
    EXPECT(Theme::is_dark());
    EXPECT(Theme::chrome(host).toolbar == QColor("#121212"));
    EXPECT(Theme::panel().text == QColor("#e9e7e1"));
    EXPECT(action->icon().cacheKey() != icon_key);
    EXPECT_EQ(Theme::chrome(private_frame).toolbar.rgba(), violet.rgba());
    EXPECT(Epoch::location_edit_style_sheet(Theme::chrome_palette(host)).contains("border-radius: 3px"));
    EXPECT(!Epoch::location_edit_style_sheet(Theme::chrome_palette(private_frame)).contains("border-radius: 3px"));
    EXPECT_EQ(host.tab_count(), 2);
    save_test_window(host, "looks-native");
    if (qEnvironmentVariableIsSet("EPOCH_LOOK_PAGE_TEST")) {
        for (auto page : { "epoch-settings"sv, "reading-list"sv, "notes"sv, "draw"sv, "dashboard"sv, "spaces"sv, "research"sv, "compare"sv, "chat"sv }) {
            auto url = URL::Parser::basic_parse(MUST(String::formatted("about:{}", page))).value();
            host.view().load_from_user_input(url);
            loop.spin_until([&] { return host.view().url() == url && !host.view().is_loading(); });
            settle(1150);
            auto name = QString::fromUtf8(page.characters_without_null_termination(), static_cast<qsizetype>(page.length()));
            save_test_window(host, "looks-" + name);
            if (page == "compare"sv || page == "notes"sv) {
                if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty()) {
                    QImage frame(path + "/looks-" + name + ".png");
                    VERIFY(!frame.isNull());
                    // This is the page, below the toolbar and away from any
                    // colored artwork. The first render must include the look.
                    EXPECT(frame.pixelColor(4, frame.height() / 2).lightness() < 60);
                    if (page == "notes"sv) {
                        // The single saved entry appears below Unsorted.
                        // Catch accidental use of the hover color as text.
                        auto region = QRect(50, 281, 145, 22);
                        int ink = 0;
                        for (auto y = region.top(); y <= region.bottom(); ++y)
                            for (auto x = region.left(); x <= region.right(); ++x)
                                ink += frame.pixelColor(x, y).lightness() > 140;
                        EXPECT(ink >= 30);
                    }
                }
            }
        }
    }
    if (Epoch::look_colors(Theme::is_dark()))
        write("looks:undo"sv);
    EXPECT_EQ(Theme::is_dark(), was_dark);
    EXPECT_EQ(Theme::chrome(host).toolbar.rgba(), original.rgba());
    EXPECT(!Epoch::look_colors(was_dark));
    EXPECT_EQ(Theme::chrome(private_frame).toolbar.rgba(), violet.rgba());
    delete &host;
}

}
