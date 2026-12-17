/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "SpaceSwitcherChecks.h"
#include <UI/Qt/Bookmarks.h>

namespace Ladybird {

static void check_quick_find(Application& app, URL::URL const& base)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& host = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 770);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto until = [&](auto condition) {
        QTimer limit;
        bool timeout = false;
        limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timeout = true; });
        limit.start(6000);
        loop.spin_until([&] { return timeout || condition(); });
        VERIFY(!timeout);
    };
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
    auto* entry = host.current_tab();
    auto address = [&](StringView item) {
        return URL::Parser::basic_parse(MUST(String::formatted("{}?lookup={}", base.serialize(), item))).value();
    };
    auto& charts = host.create_deferred_tab(address("chart"sv), BrowserWindow::TabLocation::end(), "Harbour charts");
    auto& boats = host.create_deferred_tab(address("ferry"sv), BrowserWindow::TabLocation::end(), "Harbour ferry times");
    auto& library = host.create_deferred_tab(address("maps"sv), BrowserWindow::TabLocation::end(), "Coastal walks");
    auto run = [&](StringView input) {
        EXPECT(handle_epoch_command(host.view(), input));
        settle(35);
    };
    auto dialog = [&]() {
        auto* panel = host.findChild<QDialog*>("epochQuickFind");
        VERIFY(panel && panel->isVisible());
        return panel;
    };
    auto list = [&] { return dialog()->findChild<QListWidget*>("epochLookupResults"); };
    auto query = [&] { return dialog()->findChild<QLineEdit*>("epochLookupQuery"); };
    auto choose = [&] { dialog()->findChild<QPushButton*>("epochLookupOpen")->click(); };
    run("/tabs harbour"sv);
    EXPECT_EQ(list()->count(), 2);
    EXPECT(!charts.is_loaded() && !boats.is_loaded() && !library.is_loaded());
    EXPECT(query()->text() == "harbour");
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(dialog()->grab().save(path + "/tabs-query.png"));
    query()->setText("ferry");
    EXPECT(!dialog()->findChild<QPushButton*>("epochLookupOpen")->isEnabled());
    until([&] { return list()->count() == 1 && list()->isEnabled(); });
    choose();
    until([&] { return host.current_tab() == &boats && boats.is_loaded() && !host.view().is_loading(); });
    EXPECT(!library.is_loaded() && !charts.is_loaded());

    run("/tabs #1"sv);
    EXPECT(host.current_tab() == entry);
    run("/split Coastal walks"sv);
    until([&] { return epoch_has_split(*entry) && epoch_has_split(library) && library.is_loaded(); });
    EXPECT(!charts.is_loaded());
    run("/unsplit"sv);

    // Check an address again on commit, even if the same tab still exists.
    run("/tabs charts"sv);
    EXPECT_EQ(list()->count(), 1);
    auto index = host.tab_index(&charts);
    VERIFY(index >= 0);
    VERIFY(host.definitely_close_tab(index));
    choose();
    EXPECT(host.current_tab() == entry);
    EXPECT(!dialog()->findChild<QPushButton*>("epochLookupOpen")->isEnabled());
    dialog()->reject();
    settle(30);

    auto page = address("dock"sv);
    Application::bookmarks().add_bookmark({ .url = page, .title = "Lifeboat launch times"_string, .favicon_hash = {}, .favicon_is_site_fallback = false });
    Application::history_store().record_visit(address("station"sv), "Lifeboat stations"_string);
    run("/history missing term"sv);
    query()->setText("harbour");
    query()->setText("lifeboat stations");
    until([&] { return list()->count() && list()->isEnabled(); });
    EXPECT(list()->currentItem()->text() == "Lifeboat stations");
    EXPECT(!list()->currentItem()->text().contains("launch"));
    dialog()->reject();
    settle(30);
    run("/bookmarks lifeboat"sv);
    EXPECT_EQ(list()->count(), 1);
    EXPECT(list()->currentItem()->text() == "Lifeboat launch times");
    choose();
    until([&] { return host.view().url() == page && !host.view().is_loading(); });
    EXPECT(host.current_tab() != entry);
    EXPECT(entry->url() == base);

    run("/space Coas"sv);
    EXPECT_EQ(list()->count(), 1);
    EXPECT(list()->currentItem()->text() == "Coast");
    dialog()->reject();
    settle(25);
    auto save_editor = [&](BrowserWindow& window, StringView command, StringView title, QString const& shot) {
        auto prior = window.tab_count();
        EXPECT(handle_epoch_command(window.view(), command));
        EXPECT_EQ(window.tab_count(), prior + 1);
        auto initial = window.view().url().serialize();
        EXPECT(!initial.contains("Atlas"sv));
        until([&] { return window.view().url().serialize() == "about:spaces"sv && !window.view().is_loading(); });
        window.view().setFocus();
        settle(350);
        save_test_window(window, shot);
        QKeyEvent key_down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
        QKeyEvent key_up(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier, "\r");
        QApplication::sendEvent(&window.view(), &key_down);
        QApplication::sendEvent(&window.view(), &key_up);
        until([&] { return window.view().title() == title; });
        settle(80);
    };
    auto saved = [&](StringView name) {
        JsonObject query;
        query.set("query"sv, MUST(String::from_utf8(name)));
        auto rows = Epoch::answer("spaces:list"sv, move(query));
        VERIFY(rows.has_value());
        auto items = rows->as_object().get_array("items"sv);
        VERIFY(items.has_value() && items->size() == 1);
        auto space = Epoch::answer("spaces:open"sv, items->at(0).as_object());
        VERIFY(space.has_value() && space->as_object().has_object("space"sv));
        return space->as_object().get_object("space"sv).value();
    };
    save_editor(host, "/space new Atlas"sv, "Atlas · Spaces"sv, "blank-editor");
    auto empty = saved("Atlas"sv);
    auto* workspace = open_epoch_space(empty, ShowWindow::No);
    VERIFY(workspace);
    workspace->resize(1200, 770);
    workspace->setAttribute(Qt::WA_DontShowOnScreen);
    workspace->show();
    app.set_active_window(*workspace);
    until([&] { return workspace->view().url().serialize() == "about:newtab"sv && !workspace->view().is_loading(); });
    EXPECT_EQ(workspace->tab_count(), 1);
    save_editor(*workspace, "/space rename Atlas Club"sv, "Atlas Club · Spaces"sv, "rename-editor");
    auto renamed = saved("Atlas Club"sv);
    EXPECT(open_epoch_space(renamed, ShowWindow::No) == workspace);
    EXPECT_EQ(workspace->tab_count(), 2);
    check_space_switcher(app, host, *workspace);
    workspace->hide();
    delete workspace;
    host.hide();
    delete &host;

    auto& private_window = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    private_window.setAttribute(Qt::WA_DontShowOnScreen);
    private_window.show();
    app.set_active_window(private_window);
    EXPECT(!private_window.findChild<QWidget*>("epochSpaceSwitcher"));
    until([&] { return private_window.view().title() == "Test shoreline"sv && !private_window.view().is_loading(); });
    auto& private_tab = private_window.create_deferred_tab(address("private"sv), BrowserWindow::TabLocation::end(), "Private ferry");
    for (auto command : { "/history lifeboat"sv, "/bookmarks lifeboat"sv, "/space Coast"sv, "/space new Private"sv }) {
        EXPECT(handle_epoch_command(private_window.view(), command));
        EXPECT(!private_window.findChild<QDialog*>("epochQuickFind"));
        EXPECT_EQ(private_window.tab_count(), 2);
    }
    EXPECT(handle_epoch_command(private_window.view(), "/tabs ferry"sv));
    auto* picker = private_window.findChild<QDialog*>("epochQuickFind");
    VERIFY(picker && picker->isVisible());
    auto* results = picker->findChild<QListWidget*>("epochLookupResults");
    EXPECT_EQ(results->count(), 1);
    EXPECT(results->currentItem()->text() == "Private ferry");
    EXPECT(!private_tab.is_loaded());
    picker->reject();
    settle(25);
    private_window.hide();
    delete &private_window;
    dbgln("Checked tab, split, bookmark, history and Space queries without loading unselected tabs");
}

}
