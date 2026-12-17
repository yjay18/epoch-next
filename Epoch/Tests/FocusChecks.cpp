/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/ChatDock.h>
#include <Epoch/Epoch.h>
#include <Epoch/Focus.h>
#include <Epoch/NotesDock.h>
#include <Epoch/Presentation.h>
#include <LibTest/TestCase.h>
#include <QAction>
#include <QElapsedTimer>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

void check_focus(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    bool timed = qEnvironmentVariableIsSet("EPOCH_FOCUS_TIMER_TEST");
    if (timed)
        alarm(440);
    int requests = 0;
    LocalPages pages([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++requests;
        if (path != "/map"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Other shore</title><p>West pier</p>");
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><link rel=icon href=data:,><title>Map</title>
            <style>body{height:3200px;margin:0;padding:850px 15vw 0;font:24px system-ui;background:#f8faee}input{font:inherit}</style>
            <h1>South jetty</h1><input id="note">
            <script>
                const field=document.querySelector("input");
                let started=false;
                const report=()=>{ if (started) document.title=(document.hidden?'Hidden ':'Visible ')+field.value+' '+Math.round(scrollY); };
                document.onvisibilitychange=report;
                window.onload=()=>{field.value="Unsaved";scrollTo(0,777);started=true;report();};
            </script>)HTML");
    });
    auto& host = app.new_window({ pages.url("/map"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1180, 800);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    auto* original = host.current_tab();
    auto& deferred = host.create_deferred_tab(pages.url("/deferred"sv), BrowserWindow::TabLocation::end(), "Sleeping");
    auto id = original->view().view_id();
    auto visible = [&] { return original->view().isVisible() && original->view().title() == "Visible Unsaved 777"sv; };
    auto hidden = [&] { return original->view().isHidden() && original->view().title() == "Hidden Unsaved 777"sv; };
    auto cover = [&] { return original->findChild<QWidget*>("epochFocusCover"); };
    until("start at field with scroll offset"sv, visible);
    auto answer = [](StringView what, JsonObject p) {
        auto result = Epoch::answer(what, AK::move(p));
        if (!result.has_value() || !result->is_object() || result->as_object().get_bool("ok"sv) != true)
            warnln("Focus check failed: {} {}", what, result.has_value() ? result->serialized() : String {});
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
        return JsonObject(result->as_object());
    };
    auto state = [&] {
        return answer("dashboard:get"sv, MUST(JsonValue::from_string(R"({"id":"studio"})"sv)).as_object()).get_object("board"sv).value();
    };
    auto begin = [&] {
        auto config = MUST(JsonValue::from_string(R"({"id":"studio","sites":"127.0.0.1","quiet":true,"panels":true,"minutes":6})"sv)).as_object();
        config.set("revision"sv, state().get_string("revision"sv).value());
        answer("dashboard:focusStart"sv, AK::move(config));
        until("covered with dormant WebContent"sv, [&] { return cover() && cover()->isVisible() && hidden(); });
        settle(100);
        EXPECT(!deferred.is_loaded());
    };
    auto command = [&](StringView operation) {
        auto p = MUST(JsonValue::from_string(R"({"id":"studio"})"sv)).as_object();
        p.set("command"sv, MUST(String::from_utf8(operation)));
        p.set("revision"sv, state().get_string("revision"sv).value());
        answer("dashboard:timer"sv, AK::move(p));
    };
    // These are numeric tokens only. Send nothing to macOS or the desktop.
    auto held = [] {
        auto p = MUST(JsonValue::from_string(R"({"id":782,"text":14})"sv)).as_object();
        auto decision = Epoch::answer("present:notify"sv, p);
        bool result = decision->as_object().get_bool("hold"sv).value();
        if (result)
            (void)Epoch::answer("present:withdraw"sv, AK::move(p));
        return result;
    };
    auto button = [&](char const* name) {
        auto* target = original->findChild<QPushButton*>(name);
        VERIFY(target && target->isVisible() && target->isEnabled());
        target->click();
    };
    auto enabled = Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    VERIFY(enabled.has_value());
    open_chat_dock(host.view());
    QPointer<QWidget> dock = original->findChild<QWidget*>("EpochChatDock");
    VERIFY(dock);
    auto* panel = dock->findChild<WebContentView*>();
    until("chat panel"sv, [&] { return dock->isVisible() && panel && !panel->is_loading() && panel->url().serialize_path() == "chat"sv; });
    open_notes_dock(host.view());
    QPointer<QWidget> notes_dock = original->findChild<QWidget*>("EpochNotesDock");
    VERIFY(notes_dock);
    auto* notes_panel = notes_dock->findChild<WebContentView*>();
    until("notes panel"sv, [&] { return notes_dock->isVisible() && notes_panel && !notes_panel->is_loading(); });
    auto panel_id = panel->view_id();
    EXPECT(!held());
    begin();
    EXPECT(dock->isHidden() && notes_dock->isHidden() && held());
    capture(host, "focus-cover");
    VERIFY(cover()->width() == original->width());
    host.resize(500, 550);
    settle(150);
    capture(host, "focus-compact");
    host.resize(1180, 800);
    settle(160);
    toggle_chat_dock(host.view());
    VERIFY(dock && dock->isHidden());
    auto& other = app.new_window({ pages.url("/second"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    until("second window committed"sv, [&] { return other.view().title() == "Other shore"sv && !other.view().is_loading(); });
    until("second window covered"sv, [&] { return other.findChild<QWidget*>("epochFocusCover") && other.view().isHidden(); });
    auto& priv = app.new_window({ pages.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    priv.setAttribute(Qt::WA_DontShowOnScreen);
    priv.show();
    until("private window stays separate"sv, [&] { return priv.view().title() == "Other shore"sv; });
    EXPECT(!priv.findChild<QWidget*>("epochFocusCover") && priv.view().isVisible());
    EXPECT(handle_epoch_command(priv.view(), "/focus"sv));
    EXPECT_EQ(priv.tab_count(), 1);
    delete &priv;
    host.activateWindow();
    app.set_active_window(host);
    EXPECT_EQ(requests, 3);
    button("epochFocusAllow");
    until("guest break in both regular windows"sv, [&] { return !cover() && visible() && !other.findChild<QWidget*>("epochFocusCover"); });
    EXPECT(held() && dock->isHidden());
    auto* chat_action = host.findChild<QAction*>("epochToggleChat");
    auto* notes_action = host.findChild<QAction*>("epochToggleNotes");
    VERIFY(chat_action && notes_action);
    chat_action->trigger();
    notes_action->trigger();
    EXPECT(dock->isHidden() && notes_dock->isHidden());
    EXPECT(any_of(host.view().findChildren<QLabel*>(), [](auto* label) {
        return label->text() == QStringLiteral("Chat panels are hidden during focus");
    }));
    EXPECT(any_of(host.view().findChildren<QLabel*>(), [](auto* label) {
        return label->text() == QStringLiteral("Notes panels are hidden during focus");
    }));
    EXPECT_EQ(original->view().view_id(), id);
    EXPECT(!deferred.is_loaded());
    EXPECT_EQ(requests, 3);
    delete &other;
    command("pause"sv);
    until("pause restores tray without recreating it"sv, [&] { return dock && dock->isVisible() && notes_dock && notes_dock->isVisible() && !held(); });
    EXPECT_EQ(panel->view_id(), panel_id);
    command("start"sv);
    until("new session has no old grant"sv, [&] { return cover() && hidden() && dock->isHidden() && notes_dock->isHidden(); });
    // A second reason to hold notifications outlives the Focus timer.
    auto lock = Epoch::answer("present:begin"sv, MUST(JsonValue::from_string(R"({"private":false})"sv)));
    button("epochFocusEnd");
    until("end restores original"sv, [&] { return !cover() && visible() && dock && dock->isVisible() && notes_dock && notes_dock->isVisible(); });
    EXPECT(held());
    epoch_finish_presentation(lock->as_object().get_string("session"sv).value());
    EXPECT(!held());
    EXPECT_EQ(panel->view_id(), panel_id);
    VERIFY(state().get_object("timer"sv)->get_string("status"sv) == "ready"sv);
    toggle_chat_dock(host.view());
    toggle_notes_dock(host.view());
    // WA_DeleteOnClose queues a DeferredDelete, which spin_until alone
    // does not flush inside this test's nested event loop.
    settle(80);
    VERIFY(dock.isNull() && notes_dock.isNull());
    begin();
    button("epochFocusBack");
    until("shortcut opens active studio"sv, [&] { return host.tab_count() == 3 && host.current_tab() != original && host.view().url().serialize_path() == "dashboard"sv && !host.view().is_loading(); });
    settle(550);
    auto& board = host.view();
    EXPECT(board.url().serialize().contains("id=studio"sv));
    EXPECT(!board.url().fragment().has_value());
    save_test_window(host, "focus-board");
    EXPECT(handle_epoch_command(host.view(), "/focus"sv));
    settle(180);
    EXPECT_EQ(host.tab_count(), 3);
    EXPECT_EQ(host.view().view_id(), board.view_id());
    host.activate_tab(host.tab_index(original));
    until("cover resumes on activation"sv, [&] { return cover() && cover()->isVisible(); });
    original->navigate(URL::URL::about("blank"sv));
    until("unrelated address"sv, [&] { return !cover() && original->view().isVisible() && original->url().serialize_path() == "blank"sv; });
    original->navigate(pages.url("/map"sv));
    until("new covered navigation"sv, [&] { return cover() && original->view().isHidden() && requests == 4 && !original->is_loading(); });
    button("epochFocusEnd");
    until("new page restored"sv, [&] { return !cover() && original->view().isVisible(); });
    EXPECT_EQ(requests, 4);
    EXPECT(!deferred.is_loaded());
    dbgln("Focus preserved the view, unsaved value, scroll offset and Chat. One GET for the original until explicit navigation, {} requests across two regular windows and a private window, one deferred tab.", requests);
    if (timed) {
        until("restored field state"sv, visible);
        QElapsedTimer stopwatch;
        stopwatch.start();
        begin();
        button("epochFocusAllow");
        until("break"sv, [&] { return !cover() && visible(); });
        // No polling through the Epoch Next bridge. The app wakes itself at each boundary.
        until("five minute allowance expires"sv, [&] { return cover() && hidden(); }, 325000);
        dbgln("Focus cover restored at {} ms", stopwatch.elapsed());
        EXPECT(stopwatch.elapsed() >= 300000 && stopwatch.elapsed() < 306000);
        until("focus finishes"sv, [&] { return !cover() && visible(); }, 72000);
        dbgln("Focus finished at {} ms with {} requests", stopwatch.elapsed(), requests);
        EXPECT(stopwatch.elapsed() >= 360000 && stopwatch.elapsed() < 366000);
        EXPECT(!held());
        EXPECT_EQ(requests, 4);
        auto history = answer("dashboard:activity"sv, state());
        EXPECT_EQ(history.get_u32("sessions"sv).value(), 1u);
        EXPECT_EQ(history.get_u32("minutes"sv).value(), 6u);
    }
    delete &host;
    settle(100);
}

}
