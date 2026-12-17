/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "ScheduleChecks.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Home.h>
#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>
#include <QKeyEvent>
#include <UI/Qt/Application.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

void check_home_arrivals(Application& app)
{
    if (qEnvironmentVariableIsSet("EPOCH_LOOK_CLOCK_TEST"))
        return check_look_schedule(app);
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& settings = Application::settings();
    auto configure = [&](StringView properties) {
        auto updated = Epoch::answer("setEpochSettings"sv, MUST(JsonValue::from_string(properties)));
        VERIFY(updated.has_value() && updated->is_object() && !updated->as_object().has_string("error"sv));
        auto target = Epoch::synced_new_tab_url(settings.new_tab_page_url().serialize());
        VERIFY(target.has_value());
        settings.set_new_tab_page_url(URL::Parser::basic_parse(*target).release_value());
    };
    configure(R"({"home":"shuffle","home_still":true})"sv);
    EXPECT_EQ(settings.new_tab_page_url().serialize(), "about:newtab?design=shuffle&motion=still"sv);
    auto wait_for_home = [](BrowserWindow& host) {
        until("Home scene"sv, [&] {
            auto& view = host.view();
            return !view.is_loading() && view.title() == "New Tab"sv && view.url().serialize().bytes_as_string_view().ends_with("&motion=still"sv);
        });
        auto url = host.view().url();
        dbgln("Home scene {}", url.serialize());
        EXPECT(epoch_is_new_tab(url, Application::settings().new_tab_page_url()));
        EXPECT(!url.serialize().contains("design=shuffle"sv));
        return url;
    };
    auto open_window = [&](WebView::IsPrivate privacy) -> BrowserWindow& {
        auto& window = app.new_window({ settings.new_tab_page_url() }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        window.setAttribute(Qt::WA_DontShowOnScreen);
        window.resize(1152, 760);
        window.show();
        window.activateWindow();
        app.set_active_window(window);
        return window;
    };
    auto& host = open_window(WebView::IsPrivate::No);
    auto first = wait_for_home(host);
    auto* original = host.current_tab();
    auto original_id = host.view().view_id();
    host.open_new_tab();
    auto second = wait_for_home(host);
    host.open_new_tab();
    auto third = wait_for_home(host);
    auto* latest = host.current_tab();
    EXPECT(first != second && second != third && first != third);
    host.activate_tab(0);
    EXPECT_EQ(host.current_tab(), original);
    EXPECT_EQ(host.view().view_id(), original_id);
    EXPECT(host.view().url() == first);
    EXPECT(handle_epoch_command(host.view(), "/home"sv));
    EXPECT_EQ(host.current_tab(), latest);
    EXPECT_EQ(host.tab_count(), 3);
    auto& guest = open_window(WebView::IsPrivate::Yes);
    auto guest_home = wait_for_home(guest);
    guest.open_new_tab();
    auto guest_second = wait_for_home(guest);
    EXPECT(guest_home != guest_second);
    auto& another = open_window(WebView::IsPrivate::No);
    EXPECT(wait_for_home(another) == third);
    EXPECT_EQ(another.tab_count(), 1);
    host.activateWindow();
    app.set_active_window(host);

    // Explicit choices apply to new tabs, including Home from an existing window.
    configure(R"({"home":"kinetic","home_shape":4})"sv);
    // Shuffle can randomly end on this exact shape. Ensure the expected reuse is intentional.
    auto globe = settings.new_tab_page_url();
    auto already_open = first == globe || second == globe || third == globe;
    VERIFY(handle_epoch_command(host.view(), "/home"sv));
    EXPECT(wait_for_home(host) == globe);
    EXPECT_EQ(globe.serialize(), "about:newtab?design=kinetic&shape=4&motion=still"sv);
    auto* home = host.current_tab();
    EXPECT_EQ(host.tab_count(), already_open ? 3 : 4);
    settle(250);
    save_test_window(host, "home-globe");
    host.activate_tab(1);
    EXPECT(host.view().url() == second);
    VERIFY(handle_epoch_command(host.view(), "/home"sv));
    EXPECT_EQ(host.current_tab(), home);
    EXPECT_EQ(original->url(), first);
    EXPECT_EQ(latest->url(), third);
    host.open_new_tab();
    EXPECT(wait_for_home(host) == globe);
    EXPECT(host.current_tab() != home);
    auto custom = URL::Parser::basic_parse("https://example.test/reader?design=shuffle"sv).release_value();
    EXPECT(!Epoch::synced_new_tab_url(custom.serialize()).has_value());
    EXPECT(epoch_resolve_home(custom, WebView::IsPrivate::No, HomeArrival::Tab) == custom);
    EXPECT(!epoch_is_new_tab(globe, custom));
    auto& edit = host.current_tab()->location_edit();
    edit.setFocus(Qt::ShortcutFocusReason);
    settle(80);
    edit.selectAll();
    QKeyEvent command(QEvent::KeyPress, 0, Qt::NoModifier, "/start");
    QApplication::sendEvent(&edit, &command);
    settle(80);
    EXPECT(edit.text() == "/start");
    QElapsedTimer clock;
    clock.start();
    QKeyEvent submit(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&edit, &submit);
    until("start page gallery"sv, [&] {
        return host.view().url().serialize() == "about:epoch-settings#home"sv && !host.view().is_loading();
    });
    // Check both the blue sky over Murmuration and the orange lights in
    // Road. A dialog with empty image boxes can have the correct title.
    bool painted = false;
    int probes = 0;
    while (!painted && clock.elapsed() < 7000) {
        bool seen = false;
        host.view().take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
            auto* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
            int sky = 0;
            int lights = 0;
            if (bitmap) {
                for (int y = bitmap->height() / 6; y < bitmap->height() * 3 / 5; y += 2) {
                    for (int x = bitmap->width() / 6; x < bitmap->width() * 4 / 7; x += 2) {
                        auto pixel = bitmap->get_pixel(x, y);
                        if (pixel.blue() > pixel.red() + 22)
                            ++sky;
                        if (pixel.red() > pixel.green() + 28 && pixel.green() > pixel.blue() + 10)
                            ++lights;
                    }
                }
            }
            painted = sky > 90 && lights > 35;
            seen = true;
        });
        until("gallery compositor"sv, [&] { return seen; });
        ++probes;
        if (!painted)
            settle(45);
    }
    dbgln("Home gallery after {} ms, {} probes", clock.elapsed(), probes);
    settle(180);
    save_test_window(host, "home-start");
    EXPECT(painted);
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&host.view(), &key);
    QKeyEvent release(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&host.view(), &release);
    until("return to settings"sv, [&] { return host.view().url() == URL::URL::about("epoch-settings"sv); });
    EXPECT(settings.new_tab_page_url() == globe);
}

}
