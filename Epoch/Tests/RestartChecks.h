/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Snooze/Queue.h>
#include <QDateTime>
#include <QDir>
#include <UI/Qt/StringUtils.h>
#include "ReopenRestart.h"

namespace Ladybird {

static void check_clean_restart()
{
    alarm(36);
    auto phase = qEnvironmentVariable("EPOCH_RESTART_PHASE");
    auto port = qEnvironmentVariableIntValue("EPOCH_RESTART_PORT");
    VERIFY(port > 0 && port <= 65535 && (phase == "first" || phase == "restore" || phase == "wake"));
    VERIFY(QDir::current().dirName().startsWith("epoch-restart-") && QDir("profile/config").exists());
    VERIFY(qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen");
    auto path = QDir::current().absoluteFilePath("profile").toUtf8();
    if (phase == "first") {
        auto settings = WebView::Settings::create(ak_byte_string_from_qbytearray(path + "/config/Settings.json"));
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
        settings.set_restore_previous_session(true);
    }
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, path.data(), nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--profile-path"sv, { path.data(), static_cast<size_t>(path.size()) } };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 3, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(!app->profile_is_temporary() && app->launch_restore_policy() == SessionLaunchPolicy::Everything);
    VERIFY(!Application::settings().background_networking_enabled());
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto url = [&](int i) {
        return URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/{}", port, i))).value();
    };

    auto* window = app->restore_previous_session(app->configuration_for_new_window());
    if (phase == "first") {
        VERIFY(!window);
        window = &app->new_window({ url(4) }, app->configuration_for_new_window());
    }
    VERIFY(window);
    window->resize(1200, 770);
    app->set_active_window(*window);
    HubConnection::the().async_ui_did_start();
    loop.spin_until([&] { return window->view().title() == "Field notes 4"sv && !window->view().is_loading(); });
    if (phase == "first") {
        for (int i = 0; i < 16; ++i) {
            if (i != 4)
                window->create_deferred_tab(url(i), BrowserWindow::TabLocation::at_index(i));
        }
        window->pin_tab(*window->tab_at(0));
        VERIFY(epoch_split_action(*window->tab_at(4), "join"sv, window->tab_at(5)).isEmpty());
        VERIFY(epoch_group_action(*window, "new"sv, MUST(JsonValue::from_string(R"({"selected":[1,2,3],"name":"Rock pools","color":4})"sv)).as_object()).isEmpty());
        VERIFY(epoch_group_action(*window, "fold"sv, MUST(JsonValue::from_string(R"({"group":0})"sv)).as_object()).isEmpty());
        auto* grip = window->findChild<QWidget*>("epochSplitGrip");
        VERIFY(grip);
        for (int i = 0; i < 3; ++i) {
            QKeyEvent resize(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QCoreApplication::sendEvent(grip, &resize);
        }
        auto opening = epoch_window_tabs(*window);
        dbgln("Snapshot when the partner starts loading: {} web tabs", opening.get_array("tabs"sv)->size());
        EXPECT_EQ(opening.get_array("tabs"sv)->size(), 16u);
        auto draft = Epoch::answer("spaces:preview"sv, move(opening));
        VERIFY(draft.has_value() && draft->as_object().has_string("draft"sv));
        auto& partner = window->tab_at(5)->view();
        loop.spin_until([&] { return partner.title() == "Field notes 5"sv && !partner.is_loading(); });
        auto committed = epoch_window_tabs(*window);
        auto count = committed.get_array("tabs"sv)->size();
        dbgln("Snapshot with both pages committed: {} web tabs", count);
        VERIFY(count == 16);
        auto pages = draft->as_object().get_object("pages"sv);
        VERIFY(pages.has_value() && pages->get_array("tabs"sv)->size() == 16);
        EXPECT_EQ(pages->get_array("splits"sv)->size(), 1u);
        for (size_t i = 0; i < count; ++i)
            EXPECT_EQ(pages->get_array("tabs"sv)->at(i).as_object().get_string("url"sv).value(), url(i).serialize());
        auto save = MUST(JsonValue::from_string(R"({"name":"Coast","color":"moss","keep":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15],"focus":4})"sv)).as_object();
        save.set("draft"sv, draft->as_object().get_string("draft"sv).value());
        auto result = Epoch::answer("spaces:save"sv, move(save));
        if (result.has_value() && !result->as_object().has_object("space"sv))
            dbgln("Could not save restart fixture: {}", result->serialized());
        VERIFY(result.has_value() && result->as_object().has_object("space"sv));
        restore_epoch_space(*window, result->as_object().get_object("space"sv)->get_string("revision"sv).value());
    }
    settle(900);
    VERIFY(window->tab_count() == (phase == "first" ? 16 : phase == "restore" ? 17 : 47));
    if (phase != "first") {
        auto* returned = window->tab_at(window->tab_count() - 1);
        EXPECT(!returned->is_loaded());
        EXPECT_EQ(returned->url(), url(16));
        auto reminders = Snooze::request("snooze:list"sv);
        EXPECT(reminders.get_array("items"sv)->is_empty());
    }
    auto identity = Epoch::answer("spaces:list"sv, JsonObject {});
    VERIFY(identity.has_value() && identity->as_object().has_array("items"sv));
    auto rows = identity->as_object().get_array("items"sv);
    VERIFY(rows->size() == 1);
    EXPECT(window->property("epochSpaceName").toString() == "Coast");
    EXPECT(window->property("epochSpaceColor").toString() == "moss");
    EXPECT(open_epoch_space(rows->at(0).as_object(), ShowWindow::No) == window);
    int loaded = 0;
    for (int i = 0; i < window->tab_count(); ++i) {
        auto* tab = window->tab_at(i);
        auto position = phase == "wake" && i >= 16 ? (i == 46 ? 16 : i + 1) : i;
        EXPECT_EQ(tab->url(), url(position));
        if (tab->is_loaded())
            ++loaded;
    }
    dbgln("Clean session {}: {} of {} tabs loaded", phase.toStdString().c_str(), loaded, window->tab_count());
    EXPECT_EQ(loaded, 2);
    EXPECT_EQ(window->pinned_tab_count(), 1);
    EXPECT_EQ(window->tab_index(window->current_tab()), 4);
    EXPECT(!window->tab_widget().tab_bar()->isTabVisible(2));
    EXPECT(window->tab_at(4)->isVisible() && window->tab_at(5)->isVisible());
    auto groups = epoch_group_slots(*window);
    auto splits = epoch_split_slots(*window);
    auto layouts = phase == "wake" ? 2u : 1u;
    VERIFY(groups.size() == layouts && splits.size() == layouts);
    EXPECT_EQ(groups[0].as_object().get_string("name"sv).value(), "Rock pools"sv);
    EXPECT_EQ(splits[0].as_object().get_u32("ratio"sv).value(), 560u);
    if (phase == "restore")
        reopen_after_restart(*window, url);
    if (phase == "wake") {
        EXPECT_EQ(groups[1].as_object().get_string("name"sv).value(), "Sea caves"sv);
        EXPECT(!window->tab_widget().tab_bar()->isTabVisible(21));
        EXPECT_EQ(splits[1].as_object().get_u32("ratio"sv).value(), 390u);
        EXPECT_EQ(splits[1].as_object().get_u32("left"sv).value(), 17u);
        VERIFY(!window->tab_at(0)->is_loaded());
        window->activate_tab(0);
        loop.spin_until([&] { return window->view().title() == "Field notes 0"sv && !window->view().is_loading(); });
        EXPECT(window->current_tab()->is_pinned());
        EXPECT_EQ(window->view().url(), url(0));
        EXPECT(!window->tab_at(2)->is_loaded());
    }
    if (phase == "first") {
        archive_for_restart(*window, url);
        // The browser is closing before these can come back. Tab 2 already
        // exists in the returning window, so only 16 should be inserted.
        auto& pending = window->create_deferred_tab(url(16), BrowserWindow::TabLocation::end(), "A walk after sunrise");
        auto time = static_cast<i64>(QDateTime::currentMSecsSinceEpoch() + 400);
        JsonObject plan;
        plan.set("at"sv, time);
        Snooze::close_later(pending, move(plan));
        VERIFY(window->tab_count() == 16);
        JsonObject duplicate;
        duplicate.set("url"sv, url(2).serialize());
        duplicate.set("space"sv, ak_string_from_qstring(window->property("epochSpaceId").toString()));
        duplicate.set("at"sv, time);
        duplicate.set("private"sv, false);
        duplicate.set("safe"sv, true);
        VERIFY(Snooze::request("snooze:add"sv, move(duplicate)).get_bool("ok"sv) == true);
        VERIFY(Snooze::request("snooze:list"sv).get_array("items"sv)->size() == 2);
    }
    window->session().application_quitting();
    QPointer<BrowserWindow> weak = window;
    window->close();
    loop.spin_until([&] { return !weak || weak->isHidden(); });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    alarm(0);
}

}
