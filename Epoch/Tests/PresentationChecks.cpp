/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/SplitView.h>
#include <Epoch/ToolPalette.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <LibWebView/NotificationBackend.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarksBar.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WindowToolbar.h>

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include <QAction>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

namespace Ladybird {

static void check_notification_hold()
{
    struct Backend final : WebView::NotificationBackend {
        Vector<u64> shown;
        Vector<u64> closed;
        Vector<u64> failed;
        Backend()
        {
            on_closed = [&](u64 id, ByUser) { closed.append(id); };
            on_failed = [&](u64 id) { failed.append(id); };
        }
        void show(WebView::PlatformNotification const& notice) override
        {
            shown.append(notice.id);
            EXPECT(!notice.replaces.has_value());
        }
        void close(u64 id) override { closed.append(id); }
    } backend;
    auto start = [] {
        JsonObject query;
        query.set("private"sv, false);
        auto result = Epoch::answer("present:begin"sv, move(query));
        return result->as_object().get_string("session"sv).value();
    };
    auto send = [&](u64 id, Optional<u64> replaces = {}) {
        Web::NotificationsAPI::NotificationData data;
        data.title = "Ferry service"_utf16;
        epoch_show_notification(backend, { .id = id, .page_id = Web::PageId { 11 }, .replaces = replaces, .data = move(data), .attribution = "example.test"_string, .icon = {} });
    };
    send(1);
    auto a = start();
    auto b = start();
    send(2, 1);
    send(3, 2);
    send(4);
    send(5);
    epoch_close_notification(backend, 4);
    EXPECT_EQ(backend.shown.size(), 1u);
    EXPECT_EQ(backend.closed.size(), 2u);
    EXPECT_EQ(backend.closed[0], 1u);
    EXPECT_EQ(backend.closed[1], 4u);
    epoch_finish_presentation(a, &backend);
    EXPECT_EQ(backend.shown.size(), 1u);
    epoch_finish_presentation(b, &backend);
    EXPECT_EQ(backend.shown.size(), 3u);
    EXPECT_EQ(backend.shown[1], 3u);
    EXPECT_EQ(backend.shown[2], 5u);
    EXPECT(backend.failed.is_empty());
    dbgln("Presentation: two windows held notifications, replaced one, withdrew one and delivered only the remaining two");
}

void check_presentations(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    check_notification_hold();
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(40);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    size_t requests = 0;
    LocalPages site([&](StringView path) {
        ++requests;
        if (path == "/details"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Personal details</title><input type=password>)HTML");
        if (path == "/next"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Demo</title><h1>Another page</h1>
             <script>document.onkeydown=()=>{let input=document.createElement('input'); input.type='password';
             document.body.append(input); input.focus();document.title="Focus changed"}</script>)HTML");
        return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><meta charset=utf-8><title>Workshop</title>
            <style>
            body{margin:0;background:#f7f0dc;color:#1b3444;min-height:100vh;display:grid;place-items:center}
            article{width:72%;max-width:812px;padding:8vh 0;font:18px/1.5 system-ui}
            header{letter-spacing:.16em;font-size:12px;color:#625844;margin-bottom:12vh}
            h1{font:clamp(32px,7vw,74px)/1.01 Georgia;margin:0;letter-spacing:-.047em}
            p{max-width:34em;margin:28px 0 15vh;font-size:17px}
            footer{display:flex;justify-content:space-between;border-top:1px solid #b5ab8e;padding-top:16px;font-size:13px}
            </style>
            <article><header>FIELD GUIDE &nbsp; / &nbsp; COASTLINES</header>
            <h1>Between two tides</h1>
            <p>Every six hours a new stretch of shore appears. Follow the receding water to see how its small inhabitants adapt to the changing light.</p>
            <footer><span>Shoreline workshop</span><span>01 &nbsp; / &nbsp; 08</span></footer></article>)HTML");
    });
    auto& window = app.new_window({ site.url("/workshop"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(1170, 780);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.set_active_window(window);
    auto* workshop = window.current_tab();
    auto& other = window.new_tab_from_url(site.url("/details"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until([&] { return other.view().title() == "Personal details"sv && workshop->view().title() == "Workshop"sv && !workshop->is_loading() && !other.is_loading(); });
    window.activate_tab(0);
    VERIFY(epoch_split_action(*workshop, "join"sv, &other).isEmpty());
    settle(220);
    VERIFY(workshop->isVisible() && other.isVisible());
    auto enter = [&] {
        EXPECT(handle_epoch_command(window.view(), "/present"sv));
        VERIFY(epoch_presenting(window));
    };
    auto button = [&](char const* name) {
        auto* result = window.findChild<QPushButton*>(name);
        VERIFY(result);
        return result;
    };
    auto curtain = [&] { return window.findChild<QWidget*>("epochCurtain"); };
    auto covered = [&] { return curtain() && curtain()->isVisible() && !window.tab_widget().isVisible(); };
    auto visible = [&] { return curtain() && !curtain()->isVisible() && window.tab_widget().isVisible() && window.view().isVisible(); };
    auto show = [&] {
        auto* toggle = button("epochPresentToggle");
        until([&] { return toggle->isEnabled(); });
        toggle->click();
    };
    auto end = [&] {
        button("epochPresentEnd")->click();
        settle(200);
        EXPECT(!epoch_presenting(window) && !curtain() && window.toolbar().isVisible());
    };
    auto hidden = [&] {
        EXPECT(covered());
        EXPECT(!window.toolbar().isVisible() && !window.bookmarks_bar().isVisible() && !window.tab_widget().tab_bar()->isVisible());
        EXPECT(!window.windowTitle().contains("Personal"));
    };
    dbgln("Presentation: single-pane reveal, pause, transition and sensitive form");
    enter();
    until(visible);
    settle(180);
    EXPECT(!window.toolbar().isVisible() && !window.bookmarks_bar().isVisible() && !other.isVisible());
    EXPECT(window.windowTitle().startsWith("Presenting"));
    save_test_window(window, "present-workshop");
    show();
    hidden();
    show();
    until(visible);
    button("epochPresentNext")->click();
    hidden();
    EXPECT(window.current_tab() == &other);
    show();
    until([&] { return curtain()->accessibleName().contains("stays hidden"); });
    EXPECT(button("epochPresentToggle")->text() == "Check again");
    hidden();
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (!path.isEmpty())
        EXPECT(window.grab().save(path + "/present-hidden.png"));
    button("epochPresentPrevious")->click();
    hidden();
    show();
    window.activate_tab(1);
    settle(140);
    hidden();
    window.activate_tab(0);
    show();
    until(visible);
    end();
    EXPECT(workshop->isVisible() && other.isVisible() && epoch_has_split(*workshop));
    EXPECT_EQ(requests, 2u);
    VERIFY(epoch_split_action(*workshop, "leave"sv).isEmpty());

    dbgln("Presentation: preserve the same dock and unsent question, then cover a navigation and sensitive input");
    auto enabled = Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    VERIFY(enabled.has_value() && enabled->as_object().get_bool("enabled"sv).value_or(false));
    EXPECT(handle_epoch_command(workshop->view(), "/panel"sv));
    QPointer<QWidget> dock;
    until([&] {
        dock = workshop->findChild<QWidget*>("EpochChatDock");
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> chat = dock->findChild<WebContentView*>();
    VERIFY(chat);
    auto clean = URL::URL::about("chat"sv);
    until([&] { return chat->url() == clean && chat->title() == "Chat"sv && !chat->is_loading(); });
    auto id = chat->view_id();
    // Chat removes the one-use handoff fragment immediately. Observe it
    // at delivery, then require a clean address both sides of the curtain.
    String ticket;
    auto previous = AK::move(chat->on_url_change);
    chat->on_url_change = [&](URL::URL const& url) {
        if (url.fragment().has_value() && url.fragment()->starts_with("context="sv))
            ticket = MUST(String::from_utf8(url.fragment()->substring_view(8)));
        previous(url);
    };
    EXPECT(handle_epoch_command(workshop->view(), "/ask Where is the shoreline?"sv));
    until([&] { return !ticket.is_empty() && chat->url() == clean && !chat->is_loading(); });
    chat->on_url_change = AK::move(previous);
    auto* chat_action = window.findChild<QAction*>("epochToggleChat");
    VERIFY(chat_action && chat_action->isVisible());
    EXPECT(handle_epoch_command(workshop->view(), "/notes panel"sv));
    QPointer<QWidget> notes_dock;
    until([&] {
        notes_dock = workshop->findChild<QWidget*>("EpochNotesDock");
        return notes_dock && notes_dock->isVisible();
    });
    auto* notes_action = window.findChild<QAction*>("epochToggleNotes");
    VERIFY(notes_action && notes_action->isVisible());
    enter();
    until(visible);
    EXPECT(!dock->isVisible() && !notes_dock->isVisible());
    EXPECT(!chat_action->isVisible() && !notes_action->isVisible());
    chat_action->trigger();
    notes_action->trigger();
    EXPECT(!dock->isVisible() && !notes_dock->isVisible());
    workshop->focus_location_editor();
    EXPECT(!workshop->location_edit().isVisible());
    show_epoch_tools(window);
    EXPECT(!window.findChild<QWidget*>("epochToolPalette"));
    end();
    EXPECT(chat_action->isVisible() && notes_action->isVisible());
    VERIFY(dock && dock->isVisible() && notes_dock && notes_dock->isVisible() && chat && chat->view_id() == id && chat->url() == clean);
    JsonObject inspect;
    inspect.set("id"sv, ticket);
    auto attachment = Epoch::answer("chat:inspect"sv, inspect);
    VERIFY(attachment.has_value());
    EXPECT(attachment->serialized().contains("Where is the shoreline?"sv));
    EXPECT(handle_epoch_command(window.view(), "/panel"sv));
    EXPECT(handle_epoch_command(window.view(), "/notes panel"sv));
    settle(100);

    enter();
    until(visible);
    auto next = site.url("/next"sv);
    window.view().load_from_user_input(next);
    // Hub view state and Qt's loading indicator arrive on separate messages.
    until([&] { return window.view().url() == next && window.view().title() == "Demo"sv && !workshop->is_loading() && !window.view().is_loading(); });
    hidden();
    show();
    until(visible);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g");
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_G, Qt::NoModifier, "g");
    QApplication::sendEvent(&window.view(), &down);
    QApplication::sendEvent(&window.view(), &up);
    until([&] { return workshop->view().title() == "Focus changed"sv; });
    until(covered);
    EXPECT(curtain()->accessibleName().contains("stays hidden"));
    window.resize(590, 490);
    settle(150);
    if (!path.isEmpty())
        EXPECT(window.grab().save(path + "/present-narrow.png"));
    auto& local = window.new_tab_from_url(URL::URL::about("notes"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until([&] { return local.view().url() == URL::URL::about("notes"sv) && !local.is_loading() && !local.view().is_loading(); });
    hidden();
    show();
    until([&] { return curtain()->accessibleName().contains("stays hidden"); });
    hidden();
    end();
    EXPECT_EQ(requests, 3u);
    window.activate_tab(1);
    auto& other_window = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    until([&] { return other_window.view().title() == "Workshop"sv && !other_window.view().is_loading(); });
    EXPECT(handle_epoch_command(other_window.view(), "/present"sv));
    EXPECT(!epoch_presenting(other_window));
    delete &other_window;
    enter();
    delete &window;
    settle(100);
    auto notice = Epoch::answer("present:notify"sv, MUST(JsonValue::from_string(R"({"id":202,"text":14})"sv)));
    EXPECT(notice.has_value() && notice->as_object().get_bool("hold"sv) == false);
}

}
