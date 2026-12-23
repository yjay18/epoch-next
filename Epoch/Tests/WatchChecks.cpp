/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CommandSuggestions.h>
#include <Epoch/Watch/Watch.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include "WindowShot.h"
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

namespace Ladybird {

void check_watches(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(45);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(6000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        VERIFY(condition());
    };
    auto shots = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    bool timed = qEnvironmentVariableIsSet("EPOCH_WATCH_TIMER_TEST");
    auto click = [&](QWidget& widget, QPointF at) {
        QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&widget, &down);
        QApplication::sendEvent(&widget, &up);
        settle(160);
    };

    size_t station_loads = 0;
    LocalPages site([&](StringView path) {
        if (path == "/update"sv || path == "/jump"sv || path == "/change"sv) {
            auto value = path == "/update"sv ? "3.24 m"sv : path == "/jump"sv ? "3.61 m"sv
                                                                              : "7.4 ft"sv;
            return ByteString::formatted(R"HTML(<!doctype html><link rel=icon href=data:,><title>Signal</title>
            <script>localStorage.setItem('tide', '{}')</script>)HTML",
                value);
        }
        if (path == "/details"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Details</title><p id=stamp>Open</p><input type=password>)HTML");
        if (path == "/pier"sv)
            ++station_loads;
        return ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Port station</title><link rel=icon href=data:,>
        <style>
            body{margin:0;padding:52px 118px;background:#f8f6f0;color:#142f3f;font:15px system-ui}
            header{display:flex;gap:15px;align-items:baseline}h1{font:42px Georgia;letter-spacing:-.03em;margin:0}
            header span{font-size:12px;letter-spacing:.02em;color:#406076}
            article{position:absolute;top:137px;left:120px;width:418px;height:228px;background:#183c53;color:#fcf6eb;border-radius:12px}
            h2{margin:22px 24px;font-weight:500;font-size:16px}
            strong{position:absolute;top:68px;left:24px;width:140px;font:44px Georgia;pointer-events:none}
            svg{position:absolute;bottom:0;left:0;border-radius:0 0 12px 12px}
            aside{position:absolute;left:590px;top:157px;width:240px;line-height:1.55}
            p{margin:0 0 14px;color:#51616d}b{display:block;color:#193446;margin-bottom:8px}
        </style>
        <header><h1>Harbour readings</h1><span>Station 08 &nbsp; / &nbsp; East coast</span></header>
        <article id="station"><h2>Water level at East Pier</h2><strong id="level"><span>3</span>.<span>12</span> m</strong>
        <svg width="418" height="82" viewBox="0 0 418 82"><path d="M0 50Q65 15 123 26T246 33T418 14V82H0Z" fill="#6ba6ad"/>
        <path d="M0 52C96 33 104 70 245 39T418 42V82H0Z" fill="#447d93"/>
        <path d="M0 56Q48 33 166 57T418 59V82H0Z" fill="#2a5974"/></svg></article>
        <aside><b>Tidal measurements</b><p>Height above the chart datum, measured in metres at the pier.</p>
        <p>These are sample readings from a local test page.</p></aside>
        <script>
        window.onstorage=event=>{if(event.key==='tide'){document.getElementById('level').textContent=event.newValue;document.title=event.newValue;}};
        document.onclick=()=>document.title="Unexpected click";
        </script>)HTML");
    });
    auto& window = app.new_window({ site.url("/pier"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(1200, 800);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    window.activateWindow();
    app.set_active_window(window);
    auto& view = window.view();
    auto* tab = window.current_tab();
    until([&] { return view.title() == "Port station"sv && !view.is_loading(); });
    settle(300);
    auto picker = [&] { return view.findChild<QWidget*>("epochWatchPicker"); };
    auto dialog = [&] { return window.findChild<QDialog*>("epochWatchReview"); };
    auto select = [&] {
        EXPECT(handle_epoch_command(view, "/watch East Pier"sv));
        until([&] { return picker() && picker()->isVisible(); });
        QPointF at(200, 223);
        QMouseEvent hover(QEvent::MouseMove, at, at, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(picker(), &hover);
        settle(80);
        if (!shots.isEmpty())
            EXPECT(picker()->grab().save(shots + "/watch-pick.png"));
        click(*picker(), at);
        until([&] { return dialog() && dialog()->isVisible(); });
        settle(120);
        VERIFY(!picker());
        EXPECT(dialog()->findChild<QLineEdit*>("epochWatchName")->text() == "East Pier");
        EXPECT(dialog()->findChild<QComboBox*>("epochWatchInterval")->currentData().toInt() == 30);
        for (auto name : { "epochWatchHost", "epochWatchValue" }) {
            auto* line = dialog()->findChild<QLabel*>(name);
            EXPECT(line->height() >= line->fontMetrics().height());
            EXPECT(line->height() >= line->heightForWidth(line->width()));
            EXPECT(line->visibleRegion().boundingRect().contains(line->rect()));
        }
    };
    auto current = [&] {
        auto result = Epoch::answer("dashboard:get"sv, JsonObject {});
        VERIFY(result.has_value() && result->is_object());
        auto const& items = *result->as_object().get_object("board"sv)->get_array("watches"sv);
        return items.is_empty() ? JsonObject {} : items.at(0).as_object();
    };
    auto signal = [&](StringView url, StringView value) {
        auto& next = window.new_tab_from_url(site.url(url), Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
        until([&] { return next.view().title() == "Signal"sv && view.title() == value; });
        settle(90);
    };
    dbgln("Watch: Esc and a changed review must save nothing");
    EXPECT(handle_epoch_command(view, "/watch"sv));
    until([&] { return picker() && picker()->isVisible(); });
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(picker(), &esc);
    settle(100);
    VERIFY(!picker() && current().is_empty());
    select();
    EXPECT(dialog()->findChild<QLabel*>("epochWatchValue")->text() == "3.12 m");
    EXPECT_EQ(view.title(), "Port station"sv);
    signal("/update"sv, "3.24 m"sv);
    VERIFY(dialog());
    dialog()->findChild<QPushButton*>("epochWatchSave")->click();
    until([&] { return dialog() && dialog()->findChild<QLabel*>("epochWatchProblem")->text().contains("changed"); });
    EXPECT(current().is_empty());
    dialog()->reject();
    settle(120);
    dbgln("Watch: confirm a split-digit reading, then inspect the same loaded tab without navigation");
    app.set_active_window(window);
    select();
    EXPECT(dialog()->findChild<QLabel*>("epochWatchValue")->text() == "3.24 m");
    if (!shots.isEmpty())
        EXPECT(dialog()->grab().save(shots + "/watch-dialog.png"));
    if (timed) {
        auto* choices = dialog()->findChild<QComboBox*>("epochWatchInterval");
        choices->setCurrentIndex(choices->findData(5));
        VERIFY(choices->currentData().toInt() == 5);
        alarm(355);
    }
    QElapsedTimer since_save;
    since_save.start();
    dialog()->findChild<QPushButton*>("epochWatchSave")->click();
    until([&] { return window.current_tab() != tab && window.view().title() == "Work · Dashboard"sv; });
    settle(500);
    auto* board = window.current_tab();
    EXPECT(current().get_string("value"sv) == "3.24 m"sv);
    save_test_window(window, "watch-native");
    signal("/jump"sv, "3.61 m"sv);
    app.set_active_window(window);
    auto press_check = [&] {
        auto& dashboard = window.view();
        auto height = qBound(233., dashboard.height() * .30, 286.);
        auto banner = qBound(150., dashboard.width() * .144, 190.);
        QPointF point(dashboard.width() * .035 + 75, 72. + banner + 21. + height - 31.);
        click(dashboard, point);
    };
    if (timed) {
        dbgln("Watch: awaiting the five-minute open-tab refresh with no dashboard click");
        QTimer pulse;
        pulse.start(1000);
        loop.spin_until([&] { return current().get_string("value"sv) == "3.61 m"sv || since_save.elapsed() > 320000; });
        dbgln("Watch: elapsed {} ms at the first scheduled reading", since_save.elapsed());
        EXPECT(since_save.elapsed() >= 299900 && since_save.elapsed() <= 320000);
    } else {
        press_check();
    }
    until([&] { return current().get_string("value"sv) == "3.61 m"sv; });
    EXPECT(current().get_array("history"sv)->size() == 2);
    EXPECT_EQ(current().get_string("delta"sv).value(), "+0.37"sv);
    EXPECT_EQ(station_loads, 1u);
    settle(240);
    save_test_window(window, "watch-change");
    signal("/change"sv, "7.4 ft"sv);
    press_check();
    until([&] { return current().get_string("status"sv) == "lost"sv; });
    EXPECT(current().get_string("value"sv) == "3.61 m"sv);
    EXPECT_EQ(station_loads, 1u);
    dbgln("Watch: one page load, two checks, no source reload, changed units rejected");
    settle(240);
    auto& dashboard = window.view();
    auto bottom = 72. + qBound(150., dashboard.width() * .144, 190.) + 21. + qBound(233., dashboard.height() * .30, 286.);
    click(dashboard, { dashboard.width() * .035 + 174., bottom - 31. });
    until([&] { return window.current_tab() == tab; });
    EXPECT_EQ(station_loads, 1u);
    window.activate_tab(window.tab_index(board));
    settle(220);
    auto& duplicate = window.new_tab_from_url(site.url("/pier"sv), Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    until([&] { return duplicate.view().title() == "Port station"sv && !duplicate.view().is_loading(); });
    settle(160);
    press_check();
    until([&] { return current().get_string("status"sv) == "multiple"sv; });
    EXPECT_EQ(station_loads, 2u);
    QPointer<Tab> closing(&duplicate);
    window.request_to_close_tab(window.tab_index(&duplicate));
    until([&] { return !closing || window.tab_index(closing) < 0; });
    auto details = site.url("/details"sv);
    view.load_from_user_input(details);
    until([&] { return view.url() == details && !view.is_loading() && view.title() == "Details"sv; });
    settle(300);
    VERIFY(window.current_tab() == board);
    press_check();
    until([&] { return current().get_string("status"sv) == "closed"sv; });
    EXPECT_EQ(station_loads, 2u);
    window.activate_tab(window.tab_index(tab));
    settle(120);
    EXPECT(handle_epoch_command(view, "/watch"sv));
    settle(450);
    EXPECT(!picker() && !dialog());
    auto& other = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    other.resize(1100, 780);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    until([&] { return other.view().title() == "Port station"sv && !other.view().is_loading(); });
    EXPECT(handle_epoch_command(other.view(), "/watch private"sv));
    auto rows = Epoch::command_suggestions("/watch private"_string, 8, WebView::IsPrivate::Yes);
    EXPECT(rows.has_value() && rows->is_empty());
    settle(180);
    EXPECT(!other.findChild<QWidget*>("epochWatchPicker"));
    EXPECT(current().get_string("value"sv) == "3.61 m"sv);
}

}
