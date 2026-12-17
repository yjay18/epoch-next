/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "LocalPages.h"
#include "WindowShot.h"
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>
#include <QDialog>
#include <QListWidget>

namespace Ladybird {

static void check_window_actions(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto until = [&](auto condition) {
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    int requests = 0;
    LocalPages site([&](StringView path) {
        ++requests;
        return ByteString::formatted("<!doctype html><meta charset=utf-8><title>Harbour {}</title><link rel=icon href=data:,><h1>Field reports</h1><p>Harbour {}</p>", path, path);
    });
    auto& host = app.new_window({ site.url("/base"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 795);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    app.set_active_window(host);
    HubConnection::the().async_ui_did_start();
    until([&] { return host.view().title() == "Harbour /base"sv && !host.view().is_loading(); });
    auto* pinned = host.current_tab();
    host.pin_tab(*pinned);
    auto defer = [&](StringView url, QString const& title) -> Tab* {
        return &host.create_deferred_tab(site.url(url), BrowserWindow::TabLocation::end(), title);
    };
    auto* maps = defer("/maps"sv, "Coastal walks and maps");
    auto& right = host.new_tab_from_url(site.url("/east"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    auto& left = host.new_tab_from_url(site.url("/west"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until([&] { return left.view().title() == "Harbour /west"sv && right.view().title() == "Harbour /east"sv && !left.view().is_loading() && !right.view().is_loading(); });
    auto first = left.view().view_id();
    auto second = right.view().view_id();
    VERIFY(epoch_split_action(left, "join"sv, &right).isEmpty());
    auto* saved = defer("/sea"sv, "Sea state and wind direction");
    defer("/walk"sv, "Walking guide to the headland");
    defer("/next"sv, "Tomorrow’s low tide");
    auto cmd = [&](StringView action) { EXPECT(handle_epoch_command(host.view(), action)); };
    settle(220);
    VERIFY(host.current_tab() == &left && host.tab_count() == 7 && requests == 3);
    auto group = MUST(JsonValue::from_string(R"JSON({"selected":[4,5],"name":"Tides","color":2})JSON"sv));
    VERIFY(epoch_group_action(host, "new"sv, group.as_object()).isEmpty());
    EXPECT(saved->property("epochGrouped").toBool());
    dbgln("Batch tab actions: keep the current split, left tabs and pins");
    auto review = [&] {
        auto* dialog = host.findChild<QDialog*>("epochReviewClose");
        VERIFY(dialog && dialog->isVisible());
        return dialog;
    };
    auto close_selected = [&](QDialog& dialog) {
        for (auto* button : dialog.findChildren<QPushButton*>()) {
            if (button->text().startsWith("Close ")) {
                button->click();
                settle(140);
                return;
            }
        }
        VERIFY_NOT_REACHED();
    };
    cmd("/close right"sv);
    auto* panel = review();
    VERIFY(panel->findChild<QListWidget*>()->count() == 3);
    settle(150);
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(panel->grab().save(path + "/close-right.png"));
    panel->reject();
    settle(80);
    EXPECT_EQ(host.tab_count(), 7);

    cmd("/close others"sv);
    panel = review();
    EXPECT_EQ(panel->findChild<QListWidget*>()->count(), 4);
    // Appending a tab while a review is open must invalidate the entire choice.
    defer("/birds"sv, "Birds of the Azores coast");
    close_selected(*panel);
    EXPECT_EQ(host.tab_count(), 8);
    cmd("/close right"sv);
    panel = review();
    auto* rows = panel->findChild<QListWidget*>();
    VERIFY(rows->count() == 4);
    rows->item(0)->setCheckState(Qt::Unchecked);
    close_selected(*panel);
    EXPECT_EQ(host.tab_count(), 5);
    EXPECT(host.current_tab() == &left && epoch_has_split(left) && epoch_has_split(right));
    EXPECT(host.tab_at(1) == maps && host.tab_at(4) == saved);
    EXPECT_EQ(requests, 3);

    host.activate_tab(4);
    until([&] { return saved->view().title() == "Harbour /sea"sv && !saved->view().is_loading(); });
    EXPECT(saved->property("epochGrouped").toBool());
    cmd("/ungroup"sv);
    EXPECT(!saved->property("epochGrouped").toBool());
    host.activate_tab(host.tab_index(&left));
    cmd("/close others"sv);
    close_selected(*review());
    until([&] { return host.tab_count() == 3; });
    EXPECT(host.tab_at(0) == pinned && pinned->is_pinned());
    EXPECT_EQ(requests, 4);
    cmd("/close others"sv);
    EXPECT(!host.findChild<QDialog*>("epochReviewClose"));
    auto pairs = epoch_split_slots(host);
    VERIFY(pairs.size() == 1);

    dbgln("Moving both live views to a new window");
    cmd("/move window"sv);
    auto* target = qobject_cast<BrowserWindow*>(left.window());
    VERIFY(target && target != &host);
    settle(210);
    EXPECT_EQ(host.tab_count(), 1);
    EXPECT_EQ(target->tab_count(), 2);
    EXPECT(target->current_tab() == &left && right.window() == target && epoch_has_split(right) && epoch_has_split(left));
    EXPECT_EQ(left.view().view_id(), first);
    EXPECT_EQ(right.view().view_id(), second);
    auto moved = epoch_split_slots(*target);
    VERIFY(moved.size() == 1);
    EXPECT_EQ(moved[0].as_object().get_integer<int>("left"sv).value(), 1);
    EXPECT_EQ(moved[0].as_object().get_integer<int>("right"sv).value(), 0);
    EXPECT_EQ(moved[0].as_object().get_u32("ratio"sv), pairs[0].as_object().get_u32("ratio"sv));
    EXPECT_EQ(requests, 4);
    EXPECT(handle_epoch_command(left.view(), "/move window"sv));
    EXPECT(left.window() == target && target->tab_count() == 2);
    EXPECT(right.view().isVisible() && left.view().isVisible());
    save_test_window(*target, "split-moved", &right.view());
    app.set_active_window(host);
    delete target;

    dbgln("Page commands: inspect menu, window state and content blocking");
    auto tools = app.devtools_port();
    cmd("/devtools"sv);
    EXPECT(app.inspect_menu()->isVisible());
    app.inspect_menu()->close();
    EXPECT(app.devtools_port() == tools);
    cmd("/fullscreen"sv);
    EXPECT(host.isFullScreen());
    cmd("/fullscreen"sv);
    EXPECT(!host.isFullScreen());
    auto blocking = host.view().content_blocking_snapshot();
    dbgln("Test page supports site blocking: {}", blocking.can_toggle());
    cmd("/block"sv);
    VERIFY(blocking.can_toggle() && !app.settings().background_networking_enabled());
    until([&] { return requests == 5 && !host.view().is_loading() && host.view().content_blocking_snapshot().enabled() != blocking.enabled(); });
    cmd("/block"sv);
    until([&] { return requests == 6 && !host.view().is_loading() && host.view().content_blocking_snapshot().enabled() == blocking.enabled(); });
    auto& private_window = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    until([&] { return private_window.view().title() == "Harbour /private"sv && !private_window.view().is_loading(); });
    auto count = requests;
    for (auto action : { "/capture"sv, "/inbox"sv, "/new doc"sv, "/move window"sv, "/block"sv })
        EXPECT(handle_epoch_command(private_window.view(), action));
    settle(350);
    EXPECT_EQ(private_window.tab_count(), 1);
    EXPECT_EQ(requests, count);
    auto inbox = Epoch::answer("dashboard:inbox"sv);
    VERIFY(inbox.has_value() && inbox->as_object().get_u32("total"sv) == 0u);
    dbgln("Vertical addresses and new-tab picker");
    app.set_active_window(host);
    auto* current = host.current_tab();
    auto* coast = defer("/harbour-guide"sv, "Coastal walks and maps");
    auto& strip = host.tab_widget();
    strip.set_vertical_tabs_enabled(true);
    strip.set_vertical_tabs_expanded(true);
    auto field_rect = [&] {
        auto& field = host.current_tab()->location_edit();
        return QRect(field.mapTo(&host, QPoint()), field.size());
    };
    settle(400);
    EXPECT(current->location_edit().isVisible());
    EXPECT(field_rect().width() > 100 && field_rect().right() < host.width() / 2);
    save_test_window(host, "address-left");
    auto picker = [&]() {
        app.set_active_window(host);
        auto* action = app.new_tab_action();
        VERIFY(action->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_T)));
        action->trigger();
        settle(40);
        auto* dialog = host.findChild<QDialog*>("epochNewTabPicker");
        VERIFY(dialog && dialog->isVisible());
        auto* entry = dialog->findChild<QLineEdit*>();
        VERIFY(entry && dialog->focusWidget() == entry);
        return entry;
    };
    auto press = [](QLineEdit& entry, Qt::Key key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&entry, &event);
    };
    auto* entry = picker();
    auto* results = entry->window()->findChild<QListWidget*>();
    VERIFY(results);
    EXPECT_EQ(results->count(), 2);
    entry->setText("private");
    EXPECT_EQ(results->count(), 1);
    entry->setText("coastal guide");
    EXPECT_EQ(results->count(), 2);
    EXPECT(!coast->is_loaded());
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(entry->window()->grab().save(path + "/new-tab-picker.png"));
    press(*entry, Qt::Key_Escape);
    settle(50);
    EXPECT(!host.findChild<QDialog*>("epochNewTabPicker"));
    EXPECT(host.current_tab() == current && host.tab_count() == 2 && requests == count);

    strip.set_vertical_tabs_position(WebView::VerticalTabsPosition::Right);
    settle(180);
    EXPECT(field_rect().width() > 100 && field_rect().left() > host.width() / 2);
    save_test_window(host, "address-right");
    entry = picker();
    entry->setText("COASTAL");
    press(*entry, Qt::Key_Down);
    press(*entry, Qt::Key_Return);
    until([&] { return host.current_tab() == coast && !host.view().is_loading() && host.view().title() == "Harbour /harbour-guide"sv; });
    EXPECT_EQ(host.tab_count(), 2);
    strip.set_vertical_tabs_expanded(false);
    settle(400);
    EXPECT(field_rect().width() > host.width() / 3);
    entry = picker();
    entry->setText(qstring_from_ak_string(site.url("/confirmed"sv).serialize()));
    press(*entry, Qt::Key_Return);
    until([&] { return host.tab_count() == 3 && host.view().title() == "Harbour /confirmed"sv && !host.view().is_loading(); });
    EXPECT_EQ(coast->view().title(), "Harbour /harbour-guide"sv);
    EXPECT_EQ(requests, count + 2);

    strip.set_vertical_tabs_position(WebView::VerticalTabsPosition::Left);
    strip.set_everything_in_sidebar(true);
    strip.set_vertical_tabs_expanded(true);
    settle(400);
    EXPECT(field_rect().width() > 100 && field_rect().right() < host.width() / 2);
    strip.set_vertical_tabs_enabled(false);
    settle(180);
    EXPECT(field_rect().width() > host.width() / 3);
    app.set_active_window(host);
    app.new_tab_action()->trigger();
    EXPECT_EQ(host.tab_count(), 4);
    EXPECT(!host.findChild<QDialog*>("epochNewTabPicker"));

    delete &private_window;
    delete &host;
}

}
