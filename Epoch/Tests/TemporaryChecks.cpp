/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Temporary.h>
#include <LibCore/EventLoop.h>
#include <LibMain/Main.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include "WindowChecks.h"
#include "WindowShot.h"
#include <QPointer>
#include <QTimer>
#include <unistd.h>

namespace Ladybird {

void check_temporary_browsing()
{
    alarm(80);
    auto phase = qEnvironmentVariable("EPOCH_TEMPORARY_PHASE");
    auto port = qEnvironmentVariableIntValue("EPOCH_TEMPORARY_PORT");
    bool fresh = phase == "guest" || phase == "again";
    VERIFY(qgetenv("QT_QPA_PLATFORM") == "offscreen" && port > 0 && port < 65536 && (fresh || phase == "owner"));
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    auto flags = epoch_temporary_arguments();
    VERIFY(flags == QStringList({ "--temporary-profile", "--new-window", "--private", "about:temporary" }));
    auto flag1 = flags[0].toUtf8();
    auto flag2 = flags[1].toUtf8();
    auto flag3 = flags[2].toUtf8();
    auto flag4 = flags[3].toUtf8();
    char name[] = "TestEpochWindow";
    char* argv[] = { name, flag1.data(), flag2.data(), flag3.data(), flag4.data(), nullptr };
    Vector<StringView> strings;
    int argc = fresh ? 5 : 2;
    argv[argc] = nullptr;
    for (int i = 0; i < argc; ++i)
        strings.append(StringView { argv[i], strlen(argv[i]) });
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = argc, .argv = argv, .strings = strings.span() }));
    VERIFY(QGuiApplication::platformName() == "offscreen" && app->profile_is_temporary());
    VERIFY(!app->exit_status_if_done().has_value());
    auto const& options = Application::browser_options();
    VERIFY((options.new_window == WebView::NewWindow::Private) == fresh);
    auto& loop = Core::EventLoop::current();
    auto url = [&](StringView path) {
        return URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/{}", port, path))).value();
    };
    auto wait_for = [&](BrowserWindow& host, StringView expected) {
        QTimer timer;
        timer.setSingleShot(true);
        timer.start(fresh ? 12000 : 60000);
        loop.spin_until([&] {
            auto const& title = host.view().title();
            return !timer.isActive() || (title == expected && !host.view().is_loading()) || title.utf16_view().starts_with("Failure"sv);
        });
        dbgln("Temporary profile check: {}", host.view().title());
        VERIFY(timer.isActive() && host.view().title() == expected);
    };
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto& window = app->new_window({ URL::URL::about("temporary"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes);
    window.resize(1200, 800);
    HubConnection::the().async_ui_did_start();
    wait_for(window, fresh ? "Temporary window"sv : "Open a temporary window"sv);
    if (fresh) {
        VERIFY(QApplication::quitOnLastWindowClosed());
        VERIFY(window.is_private() == WebView::IsPrivate::Yes);
        VERIFY(options.urls.size() == 1 && options.urls[0] == window.view().url());
        if (phase == "guest") {
            settle(300);
            EXPECT(window.current_tab()->location_edit().hasFocus());
            save_test_window(window, "temporary");
            window.resize(640, 760);
            settle(300);
            save_test_window(window, "temporary-narrow");
        }
    }
    EXPECT(handle_epoch_command(window.view(), "/temporary"sv));
    window.current_tab()->navigate(url(fresh ? "seed/guest"sv : "seed/owner"sv));
    wait_for(window, "Session seeded"sv);
    auto& second = app->new_window({ url(fresh ? "check/guest"sv : "check/owner"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes);
    wait_for(second, "Shared within session"sv);
    QPointer<BrowserWindow> first = &window;
    window.close();
    loop.spin_until([&] { return !first || first->isHidden(); });
    settle(90);
    if (!fresh) {
        // Keep the original private session alive while the other instance
        // changes its own cookie and local storage on the very same origin.
        second.current_tab()->navigate(url("hold/owner"sv));
        wait_for(second, "Owner state unchanged"sv);
        second.close();
        settle(120);
    } else {
        second.current_tab()->navigate(url("retained/guest"sv));
        // The old and new pages both report the same cookie. Waiting on the
        // old title can close the window before the Hub even starts the
        // navigation, which correctly cancels a stale close preflight.
        if (second.view().title() == "Shared within session"sv && !second.view().is_loading())
            dbgln("Previous guest document still current before the retained navigation");
        wait_for(second, "Guest state retained"sv);
        VERIFY(second.view().url() == url("retained/guest"sv));
        bool closed = false;
        QObject::connect(qApp, &QApplication::lastWindowClosed, qApp, [&] { closed = true; });
        QTimer::singleShot(0, &second, &QWidget::close);
        QTimer fail;
        fail.setSingleShot(true);
        QObject::connect(&fail, &QTimer::timeout, &fail, [&] {
            for (auto* object : QApplication::topLevelWidgets()) {
                if (object->isVisible())
                    dbgln("Temporary check still has visible {}, quit on close {}", object->metaObject()->className(), object->testAttribute(Qt::WA_QuitOnClose));
            }
            loop.quit(2);
        });
        fail.start(12000);
        auto status = MUST(app->execute());
        dbgln("Temporary close returned {}, lastWindowClosed {}", status, closed);
        VERIFY(status == 0 && closed);
        dbgln("Closing the last temporary window ended this instance");
    }
    alarm(0);
}

}
