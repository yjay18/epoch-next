/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "WindowShot.h"
#include <QToolButton>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>

namespace Ladybird {

static void check_ask_bar(Application& app, URL::URL const& base)
{
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& host = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1180, 770);
    host.show();
    host.activateWindow();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto configure = [&](StringView method, StringView json) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(json)));
        VERIFY(result.has_value() && result->as_object().get_bool("ok"sv).value_or(false));
    };
    auto press = [](LocationEdit& edit, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QCoreApplication::sendEvent(&edit, &event);
    };
    auto type = [&](LocationEdit& edit, QString const& text) {
        VERIFY(edit.hasFocus());
        edit.selectAll();
        QKeyEvent event(QEvent::KeyPress, 0, Qt::NoModifier, text);
        QCoreApplication::sendEvent(&edit, &event);
        settle(40);
        EXPECT(edit.text() == text);
    };
    auto focus = [&](LocationEdit& edit) {
        edit.setFocus(Qt::ShortcutFocusReason);
        settle(40);
        VERIFY(edit.hasFocus());
    };

    loop.spin_until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
    configure("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);
    auto& edit = host.current_tab()->location_edit();
    auto* button = edit.findChild<QToolButton*>("LadybirdLocationIcon");
    VERIFY(button);
    focus(edit);
    VERIFY(edit.ask_bar.available() && !edit.ask_bar.asking());
    EXPECT(!button->testAttribute(Qt::WA_TransparentForMouseEvents));
    button->click();
    VERIFY(edit.ask_bar.asking());
    EXPECT(button->text() == "Ask");
    EXPECT(button->x() > 0 && button->geometry().right() <= edit.textMargins().left() + 8);
    type(edit, "Why do the tides move a little later each day?");
    save_test_window(host, "ask-editor");
    press(edit, Qt::Key_Return);
    settle(220);
    VERIFY(host.tab_count() == 2);
    EXPECT(!edit.text().contains("tides"));
    loop.spin_until([&] { return host.view().title() == "Chat"sv && !host.view().is_loading(); });
    settle(220);
    EXPECT_EQ(host.view().url().serialize(), "about:chat"sv);
    save_test_window(host, "ask-draft");

    // A parked question keeps its original mode even after an unrelated
    // window switches back to Search. A stale commit can't fall through.
    host.activate_tab(0);
    focus(edit);
    VERIFY(edit.ask_bar.asking());
    type(edit, "Private question about a walk along the sea");
    host.activate_tab(1);
    configure("chat:setBarMode"sv, R"({"ask":false})"sv);
    host.activate_tab(0);
    focus(edit);
    EXPECT(edit.text().contains("Private question"));
    VERIFY(edit.ask_bar.asking());
    press(edit, Qt::Key_Return);
    settle(90);
    EXPECT(host.view().url() == base);
    EXPECT_EQ(host.tab_count(), 2);
    press(edit, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT(!edit.ask_bar.asking() && edit.text().isEmpty());
    press(edit, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
    EXPECT(edit.ask_bar.asking());
    auto next = URL::Parser::basic_parse(MUST(String::formatted("{}?walking", base.serialize()))).value();
    type(edit, qstring_from_ak_string(next.serialize()));
    press(edit, Qt::Key_Return);
    loop.spin_until([&] { return host.view().url() == next && !host.view().is_loading(); });
    EXPECT_EQ(host.tab_count(), 2);

    focus(edit);
    type(edit, "/mute");
    press(edit, Qt::Key_Return);
    settle(70);
    EXPECT(host.view().page_mute_state() == Web::HTML::MuteState::Muted);
    EXPECT(host.view().url() == next);
    focus(edit);
    type(edit, "What time does the tide turn?");
    configure("chat:enable"sv, R"({"enabled":false})"sv);
    press(edit, Qt::Key_Return);
    settle(100);
    EXPECT(host.view().url() == next);
    EXPECT_EQ(host.tab_count(), 2);
    edit.clearFocus();
    focus(edit);
    EXPECT(!edit.text().contains("tide"));
    EXPECT(!edit.ask_bar.available() && !edit.ask_bar.asking());
    EXPECT(button->testAttribute(Qt::WA_TransparentForMouseEvents));
    configure("chat:enable"sv, R"({"enabled":true})"sv);
    configure("chat:setBarMode"sv, R"({"ask":true})"sv);
    auto& private_window = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    private_window.show();
    private_window.activateWindow();
    app.set_active_window(private_window);
    loop.spin_until([&] { return private_window.view().title() == "Test shoreline"sv && !private_window.view().is_loading(); });
    auto& field = private_window.current_tab()->location_edit();
    focus(field);
    EXPECT(!field.ask_bar.available() && !field.ask_bar.asking());
    EXPECT(field.site_settings_button().testAttribute(Qt::WA_TransparentForMouseEvents));
    private_window.hide();
    delete &private_window;
    configure("chat:setBarMode"sv, R"({"ask":false})"sv);
    app.set_active_window(host);
    host.hide();
    delete &host;
    dbgln("Checked native Ask, mode changes, stale drafts, slash commands, navigation and disabled Chat");
}

}
