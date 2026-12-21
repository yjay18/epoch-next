/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "ContextClick.h"
#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowWait.h"
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>

#include <unistd.h>

namespace Ladybird {

static void expect_link_menu_without_mark_ai(QWidget& view, QPointF point)
{
    using namespace WindowTest;
    VERIFY(QGuiApplication::platformName() == "offscreen");
    auto global = view.mapToGlobal(point);
    QTimer poll;
    QElapsedTimer opened;
    opened.start();
    bool checked = false;
    QObject::connect(&poll, &QTimer::timeout, &view, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        auto* open_action = visible_action(*menu, QStringLiteral("Open Link in New Tab"));
        if (!open_action) {
            if (opened.elapsed() > 2700) {
                poll.stop();
                menu->close();
            }
            return;
        }
        VERIFY(!visible_action(*menu, QStringLiteral("Mark site as AI")));
        poll.stop();
        menu->close();
        checked = true;
    });
    poll.start(20);
    QMouseEvent down(QEvent::MouseButtonPress, point, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, point, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &down);
    QApplication::sendEvent(&view, &up);
    until("link context menu opens"sv, [&] { return checked || !poll.isActive(); }, 5200);
    VERIFY(checked);
}

void check_ai_marked()
{
    using namespace WindowTest;
    alarm(85);

    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    VERIFY(QDir(scratch.path()).mkpath("profile/config"));
    auto profile_path = QDir(scratch.path()).absoluteFilePath("profile").toUtf8();
    auto settings_file = ak_byte_string_from_qbytearray(profile_path + "/config/Settings.json");
    {
        auto settings = WebView::Settings::create(settings_file);
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
        settings.set_filter_list_updates_enabled(false);
        settings.set_content_blocker_enabled(true);
        settings.set_content_blocker_hide_ai_marked_content(false);
    }

    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, profile_path.data(), nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--profile-path"sv, { profile_path.data(), static_cast<size_t>(profile_path.size()) } };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 3, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));

    LocalPages site([](StringView path) -> ByteString {
        if (path == "/favicon.ico"sv)
            return {};
        return R"HTML(<!doctype html><meta charset=utf-8><title>AI Menu Test</title><link rel=icon href=data:,>
            <style>body { margin: 0; } a { display: block; width: 320px; height: 80px; }</style>
            <a id="target" href="https://www.google.com/url?q=https%3A%2F%2Fsub.marked-ai-test.example%2Fwork&sa=U">Target</a>)HTML";
    });

    auto url = site.url("/page"sv);
    auto& host = app->new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(800, 600);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app->set_active_window(host);
    until("AI menu page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url() == url && host.view().title() == "AI Menu Test"sv;
    });
    settle(120);

    QPointF link_point(80, 35);

    // 1. With hideAiMarkedContent off: "Mark site as AI" is hidden.
    expect_link_menu_without_mark_ai(host.view(), link_point);

    // 2. Turn hideAiMarkedContent on: "Mark site as AI" appears, unwraps Google /url redirect,
    //    and records registrable domain "marked-ai-test.example" (and syncs through Hub).
    Application::settings().set_content_blocker_hide_ai_marked_content(true);
    settle(60);
    context_click(host.view(), link_point, QStringLiteral("Mark site as AI"));
    until("AI site saved in settings"sv, [&] {
        return Application::settings().content_blocker_ai_sites().contains_slow("marked-ai-test.example"sv);
    });
    until("Hub synced and persisted AI site"sv, [&] {
        auto file = Core::File::open(settings_file, Core::File::OpenMode::Read);
        if (file.is_error())
            return false;
        auto bytes = file.value()->read_until_eof();
        return !bytes.is_error() && StringView { bytes.value() }.contains("marked-ai-test.example"sv);
    });

    // 3. Turn blocking off while hideAiMarkedContent stays true: "Mark site as AI" is hidden again.
    Application::settings().set_content_blocker_enabled(false);
    settle(60);
    expect_link_menu_without_mark_ai(host.view(), link_point);

    host.close();
    settle(40);
    alarm(0);
}

}
