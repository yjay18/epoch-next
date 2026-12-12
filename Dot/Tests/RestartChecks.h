/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <QDir>
#include <UI/Qt/StringUtils.h>

namespace Ladybird {

static void check_clean_restart()
{
    alarm(36);
    auto phase = qEnvironmentVariable("DOT_RESTART_PHASE");
    auto port = qEnvironmentVariableIntValue("DOT_RESTART_PORT");
    VERIFY(port > 0 && port <= 65535 && (phase == "first" || phase == "restore" || phase == "wake"));
    VERIFY(QDir::current().dirName().startsWith("dot-restart-") && QDir("profile/config").exists());
    VERIFY(qEnvironmentVariable("QT_QPA_PLATFORM") == "offscreen");
    auto path = QDir::current().absoluteFilePath("profile").toUtf8();
    if (phase == "first") {
        auto settings = WebView::Settings::create(ak_byte_string_from_qbytearray(path + "/config/Settings.json"));
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
        settings.set_restore_previous_session(true);
    }
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestDotWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, path.data(), nullptr };
    StringView strings[] = { "TestDotWindow"sv, "--profile-path"sv, { path.data(), static_cast<size_t>(path.size()) } };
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
        VERIFY(dot_split_action(*window->tab_at(4), "join"sv, window->tab_at(5)).isEmpty());
        VERIFY(dot_group_action(*window, "new"sv, MUST(JsonValue::from_string(R"({"selected":[1,2,3],"name":"Rock pools","color":4})"sv)).as_object()).isEmpty());
        VERIFY(dot_group_action(*window, "fold"sv, MUST(JsonValue::from_string(R"({"group":0})"sv)).as_object()).isEmpty());
        auto* grip = window->findChild<QWidget*>("dotSplitGrip");
        VERIFY(grip);
        for (int i = 0; i < 3; ++i) {
            QKeyEvent resize(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QCoreApplication::sendEvent(grip, &resize);
        }
    }
    settle(900);
    VERIFY(window->tab_count() == 16);
    int loaded = 0;
    for (int i = 0; i < window->tab_count(); ++i) {
        auto* tab = window->tab_at(i);
        EXPECT_EQ(tab->url(), url(i));
        if (tab->is_loaded())
            ++loaded;
    }
    dbgln("Clean session {}: {} of {} tabs loaded", phase.toStdString().c_str(), loaded, window->tab_count());
    EXPECT_EQ(loaded, 2);
    EXPECT_EQ(window->pinned_tab_count(), 1);
    EXPECT_EQ(window->tab_index(window->current_tab()), 4);
    EXPECT(!window->tab_widget().tab_bar()->isTabVisible(2));
    EXPECT(window->tab_at(4)->isVisible() && window->tab_at(5)->isVisible());
    auto groups = dot_group_slots(*window);
    auto splits = dot_split_slots(*window);
    VERIFY(groups.size() == 1 && splits.size() == 1);
    EXPECT_EQ(groups[0].as_object().get_string("name"sv).value(), "Rock pools"sv);
    EXPECT_EQ(splits[0].as_object().get_u32("ratio"sv).value(), 560u);
    if (phase == "wake") {
        VERIFY(!window->tab_at(0)->is_loaded());
        window->activate_tab(0);
        loop.spin_until([&] { return window->view().title() == "Field notes 0"sv && !window->view().is_loading(); });
        EXPECT(window->current_tab()->is_pinned());
        EXPECT_EQ(window->view().url(), url(0));
        EXPECT(!window->tab_at(2)->is_loaded());
    }
    window->session().application_quitting();
    QPointer<BrowserWindow> weak = window;
    window->close();
    loop.spin_until([&] { return !weak || weak->isHidden(); });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    alarm(0);
}

}
