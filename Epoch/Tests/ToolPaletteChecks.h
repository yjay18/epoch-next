/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/TabVolume.h>
#include <QAction>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QToolButton>

namespace Ladybird {

static void check_tools(Application& app, URL::URL const& base)
{
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& host = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1180, 740);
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
    auto* action = host.findChild<QAction*>("epochOpenTools");
    VERIFY(action && action->shortcuts().contains(QKeySequence(Qt::CTRL | Qt::Key_K)));
    QToolButton* button = nullptr;
    for (auto* tool : host.findChildren<QToolButton*>()) {
        if (tool->defaultAction() == action)
            button = tool;
    }
    VERIFY(button && button->isVisible());
    EXPECT(!button->icon().isNull());
    auto shot = [&](QWidget& widget, QString const& name) {
        if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
            EXPECT(widget.grab().save(path + "/" + name + ".png"));
    };
    auto open = [&](bool toolbar) {
        if (toolbar)
            button->click();
        else
            EXPECT(handle_epoch_command(host.view(), "/tools"sv));
        settle(40);
        auto* dialog = host.findChild<QDialog*>("epochToolPalette");
        VERIFY(dialog && dialog->isVisible());
        return dialog;
    };
    auto key = [](QWidget& edit, Qt::Key code) {
        QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
        QCoreApplication::sendEvent(&edit, &press);
    };
    auto trigger = [](QDialog& owner, QKeySequence const& key) {
        for (auto* shortcut : owner.findChildren<QShortcut*>()) {
            if (shortcut->key() != key)
                continue;
            VERIFY(QMetaObject::invokeMethod(shortcut, "activated"));
            return;
        }
        VERIFY_NOT_REACHED();
    };
    auto* dialog = open(true);
    auto* query = dialog->findChild<QLineEdit*>("epochToolSearch");
    auto* list = dialog->findChild<QListWidget*>("epochTools");
    auto* star = dialog->findChild<QPushButton*>("epochToolStar");
    auto* submit = dialog->findChild<QPushButton*>("epochToolRun");
    VERIFY(query && list && star && submit && list->count() >= 50);
    auto count = list->count();
    if (qEnvironmentVariableIsSet("EPOCH_TOOLS_BENCH")) {
        QList<qint64> times;
        for (int i = 0; i < 12; ++i) {
            for (auto text : { "r", "re", "rea", "read", "reading", "free memory", "offline copy", "/volume 45", "zoom", "" }) {
                QElapsedTimer timer;
                timer.start();
                query->setText(text);
                times.append(timer.nsecsElapsed());
            }
        }
        std::sort(times.begin(), times.end());
        dbgln("Native tools: {} commands, {} synchronous field and model updates, median {} us, p95 {} us", count, times.size(), times.at(60) / 1000, times.at(114) / 1000);
    }
    EXPECT_EQ(list->currentRow(), 0);
    key(*query, Qt::Key_Down);
    EXPECT_EQ(list->currentRow(), 1);
    key(*query, Qt::Key_Up);
    EXPECT_EQ(list->currentRow(), 0);
    dialog->findChild<QPushButton*>("epochToolsRead")->click();
    EXPECT(list->count() < count);
    EXPECT(list->count() >= 10);
    shot(*dialog, "tools-read");
    dialog->findChild<QPushButton*>("epochToolsAll")->click();
    EXPECT_EQ(list->count(), count);
    query->setText("offline copy");
    VERIFY(list->count());
    EXPECT(list->currentItem()->data(Qt::UserRole).toString() == "/reading save");
    star->click();
    EXPECT(star->text() == "Unstar");
    query->setText("viz");
    VERIFY(list->count());
    EXPECT(list->currentItem()->data(Qt::UserRole).toString() == "/visualizer");
    star->click();
    query->setText("/unsplit");
    EXPECT(!submit->isEnabled());
    query->setText("unknown command that does nothing");
    EXPECT_EQ(list->count(), 0);
    key(*query, Qt::Key_Return);
    EXPECT(dialog->isVisible());
    query->clear();
    EXPECT(list->item(0)->data(Qt::UserRole).toString() == "/reading save");
    EXPECT(list->item(1)->data(Qt::UserRole).toString() == "/visualizer");
    EXPECT_EQ(host.tab_count(), 1);
    settle(30);
    shot(*dialog, "tools");
    query->setText("/volume 36%");
    EXPECT(list->count() == 1 && list->currentItem()->text().contains("36%"));
    key(*query, Qt::Key_Return);
    settle(70);
    EXPECT_EQ(epoch_tab_volume(*host.current_tab()), 36);
    EXPECT_EQ(host.view().url(), base);
    dialog = open(false);
    query = dialog->findChild<QLineEdit*>("epochToolSearch");
    query->setText("/mute");
    trigger(*dialog, QKeySequence(Qt::CTRL | Qt::Key_D));
    query->setText("/volume 50");
    trigger(*dialog, QKeySequence(Qt::CTRL | Qt::Key_3));
    settle(90);
    EXPECT_EQ(epoch_tab_volume(*host.current_tab()), 36);
    EXPECT(host.view().page_mute_state() == Web::HTML::MuteState::Muted);
    EXPECT(handle_epoch_command(host.view(), "/unmute"sv));
    dialog = open(false);
    query = dialog->findChild<QLineEdit*>("epochToolSearch");
    query->setText("free memory");
    EXPECT(!dialog->findChild<QPushButton*>("epochToolRun")->isEnabled());
    query->setText("/volume 59%");
    key(*query, Qt::Key_Return);
    // Switch before the queued action. Neither the old tab nor a newly
    // selected one should get the volume change.
    auto& original = *host.current_tab();
    host.new_tab_from_url(base, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    settle(70);
    EXPECT_EQ(epoch_tab_volume(*host.current_tab()), 100);
    EXPECT_EQ(epoch_tab_volume(original), 36);
    loop.spin_until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
    dialog = open(true);
    query = dialog->findChild<QLineEdit*>("epochToolSearch");
    query->setText("/reading");
    key(*query, Qt::Key_Return);
    settle(100);
    EXPECT_EQ(host.tab_count(), 3);
    EXPECT_EQ(original.url(), base);
    EXPECT(handle_epoch_command(host.view(), "/close"sv));
    loop.spin_until([&] { return host.tab_count() == 2; });
    EXPECT(handle_epoch_command(host.view(), "/pin"sv));
    EXPECT(handle_epoch_command(host.view(), "/close"sv));
    settle(90);
    EXPECT_EQ(host.tab_count(), 2);
    EXPECT(host.current_tab()->is_pinned());
    dialog = open(true);
    QPointer<QDialog> pending = dialog;
    auto destination = URL::Parser::basic_parse(MUST(String::formatted("{}?place=guide", base.serialize()))).value();
    host.view().load_from_user_input(destination);
    loop.spin_until([&] { return host.view().url() == destination && !host.view().is_loading(); });
    settle(90);
    EXPECT(!pending || !pending->isVisible());
    EXPECT(handle_epoch_command(host.view(), "/help"sv));
    loop.spin_until([&] { return host.view().title() == "Epoch Next field guide"sv && !host.view().is_loading(); });
    auto* guide = host.current_tab();
    EXPECT_EQ(guide->url(), URL::URL::about("epoch"sv));
    EXPECT_EQ(host.tab_count(), 3);
    host.activate_tab(host.tab_index(&original));
    EXPECT(handle_epoch_command(host.view(), "/guide"sv));
    EXPECT_EQ(host.current_tab(), guide);
    EXPECT_EQ(host.tab_count(), 3);
    EXPECT_EQ(original.url(), base);
    delete &host;
}

}
