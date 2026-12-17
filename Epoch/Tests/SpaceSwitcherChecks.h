/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "WindowShot.h"
#include <Epoch/CommandSuggestions.h>
#include <QAbstractButton>
#include <QMenu>
#include <QToolButton>

namespace Ladybird {

static void check_space_switcher(Application& app, BrowserWindow& host, BrowserWindow& workspace)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto button = [](BrowserWindow& owner) {
        auto* button = owner.findChild<QAbstractButton*>("epochSpacesButton");
        VERIFY(button && button->isVisible());
        return button;
    };
    auto open = [&](BrowserWindow& owner) {
        button(owner)->click();
        settle(120);
        auto* menu = owner.findChild<QMenu*>("epochSpaceMenu");
        VERIFY(menu && menu->isVisible());
        return menu;
    };
    auto action = [](QMenu& menu, QString const& name) {
        for (auto* item : menu.actions()) {
            if (item->text() == name)
                return item;
        }
        return static_cast<QAction*>(nullptr);
    };
    auto* label = workspace.findChild<QToolButton*>("epochSpaceHome");
    VERIFY(label && label->isVisible());
    EXPECT(label->text() == "Atlas Club");
    auto* space_menu = open(workspace);
    auto* current = action(*space_menu, "Atlas Club");
    VERIFY(current);
    EXPECT(current->isChecked() && !current->isEnabled());
    EXPECT(action(*space_menu, "Rename Space…"));
    EXPECT(action(*space_menu, "New Space…"));
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(space_menu->grab().save(path + "/spaces-menu.png"));
    space_menu->close();
    settle(160);
    save_test_window(workspace, "space-header");

    auto initial_count = workspace.tab_count();
    auto* editor = workspace.current_tab();
    label->click();
    settle(150);
    EXPECT(workspace.view().url().serialize() == "about:newtab"sv);
    EXPECT_EQ(workspace.tab_count(), initial_count);
    EXPECT(workspace.current_tab() != editor);
    EXPECT_EQ(editor->url().serialize(), "about:spaces"sv);
    auto* home = workspace.current_tab();
    auto request = [&](StringView command, StringView expected) {
        EXPECT(handle_epoch_command(workspace.view(), command));
        loop.spin_until([&] { return !workspace.view().is_loading() && workspace.view().title() == expected; });
        settle(55);
    };
    request("/work"sv, "Work · Dashboard"sv);
    auto* work = workspace.current_tab();
    request("/personal"sv, "Personal · Dashboard"sv);
    auto* personal = workspace.current_tab();
    EXPECT(work != personal && personal != home);
    EXPECT_EQ(workspace.tab_count(), initial_count + 2);
    EXPECT(handle_epoch_command(workspace.view(), "/home"sv));
    settle(100);
    EXPECT_EQ(workspace.current_tab(), home);
    request("/dash"sv, "Personal · Dashboard"sv);
    EXPECT_EQ(workspace.current_tab(), personal);
    request("/work"sv, "Work · Dashboard"sv);
    EXPECT_EQ(workspace.current_tab(), work);
    EXPECT_EQ(workspace.tab_count(), initial_count + 2);
    EXPECT_EQ(editor->url().serialize(), "about:spaces"sv);
    save_test_window(workspace, "space-dashboard");
    EXPECT(handle_epoch_command(workspace.view(), "/dash new Reading desk"sv));
    EXPECT_EQ(workspace.tab_count(), initial_count + 3);
    auto* created = workspace.current_tab();
    EXPECT(!workspace.view().url().serialize().contains("Reading"sv));
    loop.spin_until([&] { return workspace.view().url().serialize() == "about:dashboard"sv && !workspace.view().is_loading(); });
    workspace.view().setFocus();
    settle(350);
    save_test_window(workspace, "dashboard-new");
    QKeyEvent key_down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
    QKeyEvent key_up(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier, "\r");
    QApplication::sendEvent(&workspace.view(), &key_down);
    QApplication::sendEvent(&workspace.view(), &key_up);
    loop.spin_until([&] { return workspace.view().title() == "Reading desk · Dashboard"sv; });
    settle(100);
    auto alias = Epoch::command_suggestions("/reading-desk"_string, 8, WebView::IsPrivate::No);
    VERIFY(alias.has_value() && alias->size() == 1 && alias->first().is_verbatim);
    EXPECT_EQ(alias->first().subtitle, "/reading-desk"sv);
    auto private_rows = Epoch::command_suggestions("/reading-desk"_string, 8, WebView::IsPrivate::Yes);
    EXPECT(private_rows.has_value() && private_rows->is_empty());
    request("/work"sv, "Work · Dashboard"sv);
    request("/reading-desk"sv, "Reading desk · Dashboard"sv);
    EXPECT_EQ(workspace.current_tab(), created);
    request("/personal"sv, "Personal · Dashboard"sv);
    request("/dash Reading desk"sv, "Reading desk · Dashboard"sv);
    EXPECT_EQ(workspace.current_tab(), created);
    request("/work"sv, "Work · Dashboard"sv);
    request(alias->first().text, "Reading desk · Dashboard"sv);
    EXPECT_EQ(workspace.current_tab(), created);
    EXPECT_EQ(workspace.tab_count(), initial_count + 3);
    request("/work"sv, "Work · Dashboard"sv);
    workspace.request_to_close_tab(workspace.tab_index(created));
    loop.spin_until([&] { return workspace.tab_count() == initial_count + 2; });
    auto rectangle = [&](QWidget& widget) {
        return QRect(widget.mapTo(&workspace, QPoint()), widget.size());
    };
    auto check_layout = [&] {
        auto* icon = button(workspace);
        auto* bar = workspace.tab_widget().tab_bar();
        EXPECT(workspace.rect().contains(rectangle(*icon)));
        EXPECT(!rectangle(*bar).intersects(rectangle(*icon)));
        if (label->isVisible())
            EXPECT(!rectangle(*bar).intersects(rectangle(*label)));
    };
    check_layout();
    workspace.resize(640, 740);
    settle(250);
    EXPECT(!label->isVisible());
    check_layout();
    workspace.resize(1200, 770);
    workspace.tab_widget().set_vertical_tabs_enabled(true);
    workspace.tab_widget().set_vertical_tabs_expanded(true);
    settle(480);
    check_layout();
    EXPECT(label->isVisible());
    save_test_window(workspace, "space-sidebar");
    workspace.tab_widget().set_vertical_tabs_expanded(false);
    settle(450);
    check_layout();
    EXPECT(!label->isVisible());
    workspace.tab_widget().set_vertical_tabs_enabled(false);
    settle(280);
    check_layout();
    EXPECT(label->isVisible());
    auto* host_tab = host.current_tab();
    app.set_active_window(host);
    auto* menu = open(host);
    EXPECT(!action(*menu, "Rename Space…"));
    auto* target = action(*menu, "Atlas Club");
    VERIFY(target && target->isEnabled());
    target->trigger();
    menu->close();
    settle(250);
    EXPECT_EQ(host.current_tab(), host_tab);
    EXPECT_EQ(workspace.current_tab(), work);
    EXPECT_EQ(workspace.tab_count(), initial_count + 2);
    dbgln("Reused the named Space window, Home and both boards across three tab layouts");
}

}
