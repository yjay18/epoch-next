/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "AdditionalChecks.h"
#include "LocalPages.h"
#include "WindowWait.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/Performance/Performance.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabSleep.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Settings.h>
#include <QComboBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

void check_performance(Application& app)
{
    using namespace WindowTest;
    VERIFY(QGuiApplication::platformName() == "offscreen" && app.profile_is_temporary());
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        if (path == "/edit"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Field notes</title><input oninput="document.title='Edited'">)HTML");
        return ByteString::formatted("<!doctype html><link rel=icon href=data:,><title>Station {}</title><p>Station observations</p>", path);
    });
    auto open = [&](WebView::IsPrivate privacy) -> BrowserWindow& {
        auto& host = app.new_window({ site.url("/dock"sv) }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(1200, 800);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("station"sv, [&] { return host.view().title() == "Station /dock"sv && !host.view().is_loading(); }, 18000);
        return host;
    };
    auto& host = open(WebView::IsPrivate::No);
    auto* timer = qApp->findChild<QTimer*>("epochMemoryBudget");
    VERIFY(timer && !timer->isActive());
    auto add = [&](StringView path) -> Tab* {
        auto url = site.url(path);
        auto& tab = host.new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        until("test page"sv, [&] { return tab.url() == url && !tab.view().is_loading() && !tab.view().title().is_empty(); }, 18000);
        return &tab;
    };
    auto* home = host.current_tab();
    host.pin_tab(*home);
    auto* quiet = add("/swell"sv);
    int position = host.tab_index(quiet);
    auto* form = add("/edit"sv);
    form->view().setFocus();
    click(form->view(), { 22, 18 });
    settle(120);
    QKeyEvent down(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g");
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_G, Qt::NoModifier, "g");
    QApplication::sendEvent(&form->view(), &down);
    QApplication::sendEvent(&form->view(), &up);
    until("user edits"sv, [&] { return form->view().title() == "Edited"sv; });
    auto* first = add("/wind"sv);
    auto* second = add("/tide"sv);
    EXPECT(epoch_split_action(*second, "join"sv, first).isEmpty());
    auto* foreground = add("/map"sv);
    for (int i = 0; i < 48; ++i)
        host.create_deferred_tab(site.url("/never"sv), BrowserWindow::TabLocation::end(), "Sleeping");
    auto& guest = open(WebView::IsPrivate::Yes);
    EXPECT(handle_epoch_command(guest.view(), "/performance"sv));
    EXPECT(!guest.findChild<QDialog*>("epochPerformance"));
    host.activateWindow();
    app.set_active_window(host);
    settle(360);
    EXPECT_EQ(loads, 7);
    auto review = epoch_sleep_review(host, false);
    VERIFY(review.choices.size() == 1 && review.choices.first().view_id == quiet->view().view_id());
    auto idle = Application::settings().tab_settings().discard_hidden_tabs_after_minutes;
    auto show_panel = [&]() {
        EXPECT(handle_epoch_command(host.view(), "/performance"sv));
        auto* panel = host.findChild<QDialog*>("epochPerformance");
        VERIFY(panel && panel->isVisible());
        return panel;
    };
    auto* panel = show_panel();
    auto* summary = panel->findChild<QLabel*>("epochSummary");
    auto* gauges = panel->findChild<QWidget*>("epochGauges");
    auto* poll = panel->findChild<QTimer*>("epochPerformanceReadings");
    auto* policy = panel->findChild<QComboBox*>("epochMemoryTarget");
    auto* minutes = panel->findChild<QComboBox*>("epochIdleMinutes");
    auto* apply = panel->findChild<QPushButton*>("epochPerformanceApply");
    VERIFY(policy && minutes && summary && apply && poll && gauges);
    EXPECT(!apply->isEnabled() && policy->currentData().toUInt() == 0 && minutes->currentData().toUInt() == idle);
    until("actual process data"sv, [&] { return summary->text().contains("6 loaded") && !gauges->accessibleName().contains("…"); }, 16000);
    EXPECT(summary->text().contains("48 asleep"));
    EXPECT(!gauges->accessibleName().contains("Station") && !gauges->accessibleName().contains("127.0.0.1"));
    dbgln("Native performance readings · {} · {}", summary->text().toStdString().c_str(), gauges->accessibleName().toStdString().c_str());
    capture(*panel, "performance");
    policy->setCurrentIndex(policy->findData(2048));
    minutes->setCurrentIndex(minutes->findData(30));
    EXPECT(apply->isEnabled() && !timer->isActive());
    settle(100);
    capture(*panel, "performance-change");
    panel->hide();
    EXPECT(!poll->isActive() && !timer->isActive());
    panel->show();
    EXPECT(poll->isActive());
    apply->click();
    VERIFY(timer->isActive() && timer->interval() == 30000);
    EXPECT(!apply->isEnabled() && Application::settings().tab_settings().discard_hidden_tabs_after_minutes == 30);
    EXPECT_EQ(Performance::configuration().get_u32("goal"sv).value(), 2048u);
    EXPECT(!Performance::apply(0, idle, 15, 0).get_bool("ok"sv).value_or(true));
    panel->reject();
    settle(200);
    EXPECT_EQ(loads, 7);

    if (qEnvironmentVariableIsSet("EPOCH_PERFORMANCE_TIMED")) {
        // Keep real process/tab ownership, eligibility and tab unloading.
        // Add an artificial 3 GiB reading instead of allocating any RAM.
        Performance::install([] {
            auto processes = HubConnection::the().process_snapshots();
            WebView::ProcessSnapshot synthetic;
            synthetic.child_id = NumericLimits<u64>::max();
            synthetic.type = WebView::ProcessType::UI;
            synthetic.memory_usage_bytes = 3ULL * 1024 * 1024 * 1024;
            processes.append(AK::move(synthetic));
            return processes;
        });
        QElapsedTimer elapsed;
        elapsed.start();
        int samples = 0;
        auto ticks = QObject::connect(timer, &QTimer::timeout, &host, [&] { ++samples; });
        VERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        EXPECT(host.tab_at(position)->is_loaded());
        until("measured sustained pressure"sv, [&] { return !host.tab_at(position)->is_loaded(); }, 108000);
        QObject::disconnect(ticks);
        EXPECT(elapsed.elapsed() >= 60000 && samples >= 3);
        EXPECT(host.current_tab() == foreground && home->is_loaded() && first->is_loaded() && second->is_loaded() && form->is_loaded());
        EXPECT(form->view().title() == "Edited"sv && guest.view().title() == "Station /dock"sv);
        EXPECT_EQ(loads, 7);
        dbgln("Memory target: {} samples over {}ms with synthetic pressure. One eligible page slept, no reloads.", samples, elapsed.elapsed());
    }
    EXPECT(handle_epoch_command(host.view(), "/limiter"sv));
    panel = host.findChild<QDialog*>("epochPerformance");
    VERIFY(panel);
    policy = panel->findChild<QComboBox*>("epochMemoryTarget");
    minutes = panel->findChild<QComboBox*>("epochIdleMinutes");
    EXPECT_EQ(policy->currentData().toUInt(), 2048u);
    policy->setCurrentIndex(policy->findData(0));
    minutes->setCurrentIndex(minutes->findData(idle));
    panel->findChild<QPushButton*>("epochPerformanceApply")->click();
    EXPECT(!timer->isActive() && Application::settings().tab_settings().discard_hidden_tabs_after_minutes == idle);
    if (!qEnvironmentVariableIsSet("EPOCH_PERFORMANCE_TIMED")) {
        panel->findChild<QPushButton*>("epochPerformanceReview")->click();
        settle(150);
        auto* list = host.findChild<QDialog*>("epochSleepDialog");
        VERIFY(list && list->isVisible());
        list->reject();
    } else {
        panel->reject();
    }
    settle(150);
    EXPECT(!host.findChild<QDialog*>("epochPerformance"));
    EXPECT_EQ(loads, 7);
    delete &guest;
    delete &host;
    settle(170);
}

}
