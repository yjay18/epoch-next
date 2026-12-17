/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/SessionLayout.h>

namespace Ladybird {

static void check_session_layout(Application& app, BrowserWindow& anchor, URL::URL const& base)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == QStringLiteral("offscreen"));
    dbgln("Testing a coalesced window layout, instant close and full-window reopen");
    auto& host = app.new_window({ base }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 770);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    app.set_active_window(host);

    auto& loop = Core::EventLoop::current();
    auto until = [&](auto condition) {
        QTimer limit;
        bool timeout = false;
        limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timeout = true; });
        limit.start(6000);
        loop.spin_until([&] { return timeout || condition(); });
        VERIFY(!timeout);
    };
    until([&] { return host.view().title() == "Test shoreline"sv && !host.view().is_loading(); });
    VERIFY(host.session_window_id().has_value());
    auto id = host.session_window_id().value();
    auto* layouts = host.session().epoch_layouts();
    VERIFY(layouts);
    EXPECT(MUST(layouts->read(id)).is_empty());
    auto* left = host.current_tab();
    auto& right = host.new_tab_from_url(base, Web::HTML::ActivateTab::No, BrowserWindow::TabLocation::end());
    until([&] { return right.is_loaded() && right.view().title() == "Test shoreline"sv && !right.view().is_loading(); });
    auto& folded = host.create_deferred_tab(base, BrowserWindow::TabLocation::end(), "Duplicate address");
    auto& last = host.create_deferred_tab(base, BrowserWindow::TabLocation::end(), "Another tab");
    auto first = left->session_tab_id();
    auto second = right.session_tab_id();
    VERIFY(first.has_value() && second.has_value() && first != second);
    VERIFY(epoch_split_action(*left, "join"sv, &right).isEmpty());
    auto group = [&](StringView op, StringView data) {
        return epoch_group_action(host, op, MUST(JsonValue::from_string(data)).as_object());
    };
    VERIFY(group("new"sv, R"({"selected":[2,3],"name":"Tide tables","color":2})"sv).isEmpty());
    VERIFY(group("fold"sv, R"({"group":0})"sv).isEmpty());
    auto expected = encode_epoch_layout(host);
    VERIFY(expected.has_value() && !expected->is_empty() && !expected->contains("shore"sv));
    until([&] { return MUST(layouts->read(id)) == *expected; });
    EXPECT(!folded.is_loaded() && !last.is_loaded());
    // Close before the debounce timer fires. Reopening must use the final
    // spelling and divider position, and must not match by the identical URLs.
    auto* grip = host.findChild<QWidget*>("epochSplitGrip");
    VERIFY(grip && grip->isVisible());
    QKeyEvent resize(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(grip, &resize);
    auto ratio = epoch_split_slots(host)[0].as_object().get_u32("ratio"sv).value();
    EXPECT(ratio > 500);
    VERIFY(group("edit"sv, R"({"group":0,"name":"Moon & tide","color":5})"sv).isEmpty());
    auto final_layout = encode_epoch_layout(host);
    VERIFY(final_layout.has_value() && *expected != *final_layout);
    EXPECT_EQ(MUST(layouts->read(id)), *expected);
    QPointer<BrowserWindow> closing(&host);
    host.close();
    until([&] { return !closing || closing->isHidden(); });
    app.set_active_window(anchor);
    EXPECT_EQ(MUST(layouts->read(id)), *final_layout);
    app.reopen_recently_closed_tab(&anchor, id);
    BrowserWindow* reopened = nullptr;
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* candidate = qobject_cast<BrowserWindow*>(widget);
        if (!candidate || candidate == closing || candidate->tab_count() != 4)
            continue;
        if (candidate->tab_at(0)->session_tab_id() == first)
            reopened = candidate;
    }
    VERIFY(reopened);
    reopened->resize(1200, 770);
    until([&] { return reopened->view().title() == "Test shoreline"sv && !reopened->view().is_loading(); });
    EXPECT_EQ(reopened->tab_at(1)->session_tab_id(), second);
    EXPECT_EQ(reopened->session_window_id().value(), id);
    EXPECT_EQ(MUST(layouts->read(id)), *final_layout);
    EXPECT(!reopened->tab_at(2)->is_loaded() && !reopened->tab_at(3)->is_loaded());
    EXPECT(epoch_has_split(*reopened->tab_at(0)) && epoch_has_split(*reopened->tab_at(1)));
    EXPECT(!epoch_has_split(*reopened->tab_at(2)));
    auto groups = epoch_group_slots(*reopened);
    VERIFY(groups.size() == 1);
    EXPECT_EQ(groups[0].as_object().get_string("name"sv).value(), "Moon & tide"sv);
    EXPECT(groups[0].as_object().get_bool("folded"sv).value());
    EXPECT(!reopened->tab_widget().tab_bar()->isTabVisible(3));
    EXPECT_EQ(encode_epoch_layout(*reopened).value(), *final_layout);
    auto next_id = reopened->session_window_id().value();
    until([&] { return MUST(layouts->read(next_id)) == *final_layout; });
    EXPECT_EQ(epoch_split_slots(*reopened)[0].as_object().get_u32("ratio"sv).value(), ratio);
    VERIFY(epoch_split_action(*reopened->tab_at(0), "leave"sv).isEmpty());
    VERIFY(epoch_group_action(*reopened, "ungroup"sv, MUST(JsonValue::from_string(R"({"group":0})"sv)).as_object()).isEmpty());
    until([&] { return MUST(layouts->read(next_id)).is_empty(); });
    app.set_active_window(anchor);
    reopened->hide();
    delete reopened;
    dbgln("Recovered the final group, fold and {} / {} split across four identical URLs", ratio, 1000 - ratio);
}

}
