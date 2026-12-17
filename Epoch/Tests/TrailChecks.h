/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Trail.h>
#include <UI/Qt/StringUtils.h>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>

namespace Ladybird {

static void check_tab_trail(Application& app, URL::URL const& base)
{
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto address = [&](StringView item) {
        return URL::Parser::basic_parse(MUST(String::formatted("{}?place={}", base.serialize(), item))).value();
    };
    auto& host = app.new_window({ address("guide"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.resize(1180, 740);
    host.show();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
    };
    auto wait_for = [&](StringView item) {
        auto expected = address(item);
        bool timed_out = false;
        QTimer limit;
        limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timed_out = true; });
        limit.start(4500);
        loop.spin_until([&] { return timed_out || (host.view().url() == expected && !host.view().is_loading()); });
        limit.stop();
        if (timed_out)
            dbgln("Trail expected {}, received {}", expected, host.view().url());
        VERIFY(!timed_out);
        settle(120);
    };
    auto visit = [&](StringView item) {
        host.view().load_from_user_input(address(item));
        wait_for(item);
    };
    auto open_trail = [&]() {
        EXPECT(handle_epoch_command(host.view(), "/trail"sv));
        auto* dialog = host.findChild<QDialog*>("epochTrailDialog");
        VERIFY(dialog);
        settle(85);
        return dialog;
    };
    auto open_row = [&](QDialog* dialog, int row) {
        auto* pages = dialog->findChild<QListWidget*>("epochTrailList");
        VERIFY(pages && pages->count() > row);
        pages->setCurrentRow(row);
        auto* confirm = dialog->findChild<QPushButton*>("epochVisitTrailPage");
        VERIFY(confirm && confirm->isEnabled());
        confirm->click();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    wait_for("guide"sv);
    visit("kelp"sv);
    visit("reef"sv);
    host.view().traverse_the_history_by_delta(-2);
    wait_for("guide"sv);
    visit("cliffs"sv);
    visit("pools"sv);
    visit("shelter"sv);
    auto* dialog = open_trail();
    auto* pages = dialog->findChild<QListWidget*>("epochTrailList");
    VERIFY(pages);
    dbgln("Tab trail: {} stops after a two-step traversal and a new branch", pages->count());
    for (int i = 0; i < pages->count(); ++i)
        dbgln("  Trail item {}: {}", i, ak_string_from_qstring(pages->item(i)->text()));
    if (auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR"); !path.isEmpty())
        EXPECT(dialog->grab().save(path + "/tab-trail.png"));
    VERIFY(pages->count() == 6);
    EXPECT_EQ(pages->currentRow(), 5);
    EXPECT(pages->item(2)->text() == QStringLiteral("Life along the reef"));
    auto* filter = dialog->findChild<QLineEdit*>();
    VERIFY(filter);
    filter->setText("REEF");
    EXPECT_EQ(pages->count(), 1);
    filter->clear();
    EXPECT_EQ(pages->count(), 6);
    // A live ancestor uses a real history traversal, leaving Forward intact.
    open_row(dialog, 3);
    wait_for("cliffs"sv);
    host.view().traverse_the_history_by_delta(1);
    wait_for("pools"sv);
    // An abandoned branch with the same step number must open its own URL.
    dialog = open_trail();
    open_row(dialog, 2);
    wait_for("reef"sv);
    EXPECT_EQ(host.tab_count(), 1);
    QPointer<QDialog> final_dialog = open_trail();
    epoch_clear_trails();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT(final_dialog.isNull());
    dialog = open_trail();
    EXPECT_EQ(dialog->findChild<QListWidget*>("epochTrailList")->count(), 0);
    dialog->reject();
    dbgln("Verified the live history path, a discarded branch and the clear-history boundary");
    host.hide();
    delete &host;
}

}
