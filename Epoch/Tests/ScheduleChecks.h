/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <Epoch/Epoch.h>
#include <Epoch/Looks.h>
#include <LibURL/URL.h>
#include <QDateTime>
#include <UI/Qt/Application.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>

namespace Ladybird {

static void check_look_schedule(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    alarm(105);
    auto open_window = [&](StringView name) -> BrowserWindow& {
        auto url = URL::URL::about(name);
        auto& host = app.new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(1200, 862);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("open Epoch Next surface"sv, [&] { return host.view().url() == url && !host.view().is_loading(); });
        return host;
    };
    auto& guide = open_window("epoch"sv);
    auto& settings = open_window("epoch-settings"sv);
    until("ready for an in-place palette change"sv, [&] { return guide.view().title() == "Epoch Next field guide"sv; });
    settle(220);
    auto guide_view = guide.view().view_id();
    auto settings_view = settings.view().view_id();
    auto guide_renderer = guide.view().web_content_pid();
    auto settings_renderer = settings.view().web_content_pid();
    auto on_guide = move(guide.view().on_load_start);
    auto on_settings = move(settings.view().on_load_start);
    int reloads = 0;
    guide.view().on_load_start = [&] { ++reloads; on_guide(); };
    settings.view().on_load_start = [&] { ++reloads; on_settings(); };
    auto apply = [&](StringView method, JsonArray steps) {
        auto current = Epoch::answer("looks:get"sv);
        JsonObject request;
        request.set("revision"sv, current->as_object().get_string("revision"sv).value());
        request.set("id"sv, "classic"_string);
        request.set("mode"sv, "schedule"_string);
        request.set("schedule"sv, move(steps));
        JsonObject adjust;
        adjust.set("strength"sv, 0);
        request.set("adjust"sv, move(adjust));
        auto result = Epoch::answer(method, move(request));
        VERIFY(result.has_value() && result->as_object().get_bool("ok"sv).value_or(false));
        Epoch::refresh_look();
    };
    auto step = [](QDateTime const& when, StringView mode, StringView look) {
        JsonObject rule;
        rule.set("at"sv, ak_string_from_qstring(when.toString("HH:mm")));
        rule.set("scheme"sv, MUST(String::from_utf8(mode)));
        rule.set("look"sv, MUST(String::from_utf8(look)));
        return rule;
    };
    // Read pixels from the compositor, never the surrounding desktop.
    auto sample = [](BrowserWindow& host) {
        Optional<QColor> color;
        host.view().take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
            VERIFY(frame.has_value() && frame->is_valid() && frame->bitmap());
            auto pixel = frame->bitmap()->get_pixel(7, 7);
            color = QColor(pixel.red(), pixel.green(), pixel.blue());
        });
        until("sample appearance"sv, [&] { return color.has_value(); });
        return color.release_value();
    };
    EXPECT(!qApp->findChild<QTimer*>("epochLookSchedule"));
    auto now = QDateTime::currentDateTime();
    auto after = now.addSecs(now.time().second() < 54 ? 60 : 120);
    auto boundary = after.toMSecsSinceEpoch() - after.time().second() * 1000 - after.time().msec();
    JsonArray steps;
    steps.must_append(step(now.addSecs(-600), "light"sv, "classic"sv));
    steps.must_append(step(after, "dark"sv, "ink"sv));
    apply("looks:apply"sv, move(steps));
    auto* timer = qApp->findChild<QTimer*>("epochLookSchedule");
    VERIFY(timer && timer->isActive() && timer->isSingleShot());
    auto old_toolbar = Theme::chrome(guide).toolbar;
    EXPECT(!Theme::is_dark());
    EXPECT(Theme::chrome(settings).toolbar == old_toolbar);
    settle(480);
    EXPECT(sample(guide) == QColor("#f7f5ef"));
    EXPECT(sample(settings) == QColor("#f7f5ef"));
    save_test_window(guide, "scheduled-day");
    dbgln("Scheduled palette waiting {} ms, single timer", timer->remainingTime());
    until("real next local minute"sv, [&] { return Theme::is_dark(); }, 75000);
    auto lag = QDateTime::currentMSecsSinceEpoch() - boundary;
    dbgln("Scheduled palette changed {} ms from boundary, next wake {} ms", lag, timer->remainingTime());
    EXPECT(lag >= -2 && lag < 3000);
    EXPECT(timer->isActive() && timer->remainingTime() > 30 * 60 * 1000);
    auto toolbar = Theme::chrome(guide).toolbar;
    EXPECT(Theme::chrome(settings).toolbar == toolbar);
    EXPECT(toolbar == QColor("#121212") && toolbar != old_toolbar);
    settle(450);
    EXPECT(sample(guide) == QColor("#121212"));
    EXPECT(sample(settings) == QColor("#121212"));
    save_test_window(guide, "scheduled-night");
    EXPECT_EQ(guide.view().view_id(), guide_view);
    EXPECT_EQ(settings.view().view_id(), settings_view);
    EXPECT_EQ(guide.view().web_content_pid(), guide_renderer);
    EXPECT_EQ(settings.view().web_content_pid(), settings_renderer);
    EXPECT_EQ(reloads, 0);
    guide.view().on_load_start = move(on_guide);
    settings.view().on_load_start = move(on_settings);
    apply("looks:undo"sv, {});
    EXPECT(!timer->isActive());
    EXPECT(!Epoch::look_colors(Theme::is_dark()));
}

}
