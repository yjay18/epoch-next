/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "AdditionalChecks.h"
#include "ContextClick.h"
#include "LocalPages.h"
#include "WindowShot.h"
#include <Epoch/BrowserTools.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <Epoch/TabVolume.h>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QLabel>
#include <QPushButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/TabBar.h>

namespace Ladybird {
namespace {

using namespace WindowTest;

QPoint point(TabBar& bar, int index)
{
    VERIFY(index >= 0 && index < bar.count());
    if (bar.tab_layout() == TabLayout::Horizontal) {
        auto rect = bar.tabRect(index);
        return { rect.center().x() - bar.tabRect(0).left(), bar.height() / 2 };
    }
    auto name = QStringLiteral("Position %1").arg(index);
    bar.setTabToolTip(index, name);
    for (int y = 0; y < bar.height(); ++y) {
        if (auto info = bar.tooltip_at({ 55, y }); info.has_value() && info->text == name)
            return { 55, y + 11 };
    }
    VERIFY_NOT_REACHED();
}

void mouse(TabBar& bar, QEvent::Type type, QPoint at, Qt::KeyboardModifiers keys = Qt::NoModifier)
{
    QMouseEvent event(type, at, bar.mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
    QApplication::sendEvent(&bar, &event);
}

void pick(BrowserWindow& host, int index, Qt::KeyboardModifiers keys = Qt::ControlModifier)
{
    auto& bar = *host.tab_widget().tab_bar();
    auto at = point(bar, index);
    mouse(bar, QEvent::MouseButtonPress, at, keys);
    mouse(bar, QEvent::MouseButtonRelease, at, keys);
}

QList<int> picked(BrowserWindow& host)
{
    QList<int> rows;
    for (int i = 0; i < host.tab_count(); ++i)
        if (host.tab_at(i)->property("epochPicked").toBool())
            rows.append(i);
    return rows;
}

QMenu& menu(BrowserWindow& host, int index)
{
    VERIFY(index >= 0 && picked(host).contains(index));
    auto& bar = *host.tab_widget().tab_bar();
    auto at = point(bar, index);
    QContextMenuEvent open(QContextMenuEvent::Mouse, at, bar.mapToGlobal(at));
    QApplication::sendEvent(&bar, &open);
    auto* menu = host.findChild<QMenu*>("epochSelectionMenu");
    VERIFY(menu && menu->isVisible());
    return *menu;
}

void run(QMenu& menu, QString const& label)
{
    auto* action = visible_action(menu, label);
    if (!action) {
        for (auto* item : menu.actions())
            dbgln("Selection item {}", item->text().toStdString().c_str());
    }
    VERIFY(action && action->isEnabled());
    action->trigger();
    menu.close();
    settle(220);
}

}

void check_tab_selection(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        if (path == "/edit"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Field notes</title><button onclick='document.title="Edited"'>Change</button><script>window.onbeforeunload=()=>true;</script>)HTML");
        return ByteString::formatted(R"HTML(<!doctype html><link rel=icon href=data:,><title>Coast {}</title><style>body{{margin:90px;background:#f9f8f4;font:18px system-ui;color:#254942}}h1{{font:54px Georgia}}small{{text-transform:uppercase;letter-spacing:.25em}}</style><small>Harbour survey</small><h1>Field observations</h1><p>Tidal pools and sea walls</p>)HTML", path);
    });
    auto open = [&](StringView path, WebView::IsPrivate privacy = WebView::IsPrivate::No) -> BrowserWindow& {
        auto url = site.url(path);
        auto& host = app.new_window({ url }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(1270, 765);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("coast document"sv, [&] { return host.view().url() == url && !host.view().is_loading(); });
        settle(190);
        return host;
    };
    auto defer = [&](BrowserWindow& host, StringView path, QString const& name) -> Tab* {
        return &host.create_deferred_tab(site.url(path), BrowserWindow::TabLocation::end(), name);
    };
    auto& host = open("/guide"sv);
    auto& bar = *host.tab_widget().tab_bar();
    auto* guide = host.current_tab();
    auto* pier = defer(host, "/pier"sv, "West pier");
    auto* beach = defer(host, "/beach"sv, "Beach notes");
    auto* tide = defer(host, "/tide"sv, "Tide charts");
    auto* sea = defer(host, "/sea"sv, "Sea state");
    auto* map = defer(host, "/map"sv, "Walking map");
    auto* weather = defer(host, "/weather"sv, "Weather");
    settle(300);
    pick(host, 2);
    pick(host, 4);
    EXPECT(picked(host) == QList<int>({ 0, 2, 4 }));
    pick(host, 2);
    EXPECT(picked(host) == QList<int>({ 0, 4 }));
    pick(host, 3, Qt::ShiftModifier);
    EXPECT(picked(host) == QList<int>({ 0, 1, 2, 3 }));
    EXPECT(loads == 1 && host.current_tab() == guide);
    capture(bar, "strip-range");
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&host.view(), &escape);
    EXPECT(picked(host).isEmpty());
    pick(host, 2);
    pick(host, 4);
    auto& selected = menu(host, 2);
    EXPECT(!visible_action(selected, "Compare 3 tabs"));
    capture(selected, "strip-actions");
    run(selected, "Bookmark 3 tabs");
    auto& bookmarks = Application::bookmark_store();
    for (auto* tab : { guide, beach, sea })
        EXPECT(bookmarks.is_bookmarked(tab->epoch_snapshot_url()));
    EXPECT(!bookmarks.is_bookmarked(tide->epoch_snapshot_url()));
    auto folders = bookmarks.root_items().size();
    pick(host, 2);
    pick(host, 4);
    run(menu(host, 0), "Bookmark 3 tabs");
    EXPECT_EQ(bookmarks.root_items().size(), folders);
    pick(host, 2);
    pick(host, 4);
    run(menu(host, 2), "Mute 3 tabs");
    until("active tab muted"sv, [&] { return epoch_tab_muted(*guide); });
    EXPECT(epoch_tab_muted(*sea) && epoch_tab_muted(*beach) && !epoch_tab_muted(*pier));
    EXPECT(loads == 1 && !sea->is_loaded() && !beach->is_loaded());

    pick(host, 2);
    pick(host, 4);
    auto start = point(bar, 2);
    auto finish = point(bar, 5) + QPoint(8, 0);
    mouse(bar, QEvent::MouseButtonPress, start);
    mouse(bar, QEvent::MouseMove, finish);
    auto* badge = bar.findChild<QLabel*>("epochDragTabs");
    VERIFY(badge && badge->isVisible() && badge->text() == "3 tabs");
    capture(bar, "strip-drag");
    mouse(bar, QEvent::MouseButtonRelease, finish);
    settle(320);
    EXPECT(host.current_tab() == guide && loads == 1);
    QList<Tab*> order { pier, tide, map, guide, beach, sea, weather };
    for (int i = 0; i < host.tab_count(); ++i)
        EXPECT_EQ(host.tab_at(i), order[i]);
    EXPECT(picked(host).isEmpty());
    pick(host, 5, Qt::ShiftModifier);
    run(menu(host, 4), "Pin 3 tabs");
    EXPECT(host.pinned_tab_count() == 3 && host.tab_at(0) == guide && host.tab_at(1) == beach && host.tab_at(2) == sea);
    pick(host, 2, Qt::ShiftModifier);
    auto& pins = menu(host, 2);
    EXPECT(!visible_action(pins, "Close 3 tabs"));
    run(pins, "Unpin 3 tabs");
    EXPECT(!host.pinned_tab_count() && host.tab_at(0) == guide && host.tab_at(1) == beach && host.tab_at(2) == sea);
    host.tab_widget().set_vertical_tabs_enabled(true);
    host.tab_widget().set_vertical_tabs_expanded(true);
    settle(450);
    pick(host, 2, Qt::ShiftModifier);
    EXPECT(picked(host) == QList<int>({ 0, 1, 2 }));
    capture(bar, "strip-column");
    run(menu(host, 2), "Add 3 tabs to new group…");
    auto* naming = host.findChild<QInputDialog*>("epochGroupSelection");
    VERIFY(naming && naming->isVisible());
    naming->setTextValue("Survey");
    naming->accept();
    settle(270);
    auto groups = epoch_group_slots(host);
    VERIFY(groups.size() == 1 && groups[0].as_object().get_array("slots"sv)->size() == 3);
    VERIFY(loads == 1 && !sea->is_loaded() && !beach->is_loaded() && host.current_tab() == guide);
    dbgln("Selection: one GET through pick, range, toggle, escape, bookmark twice, mute, drag, pin and group in both strip layouts");
    host.tab_widget().set_vertical_tabs_enabled(false);
    settle(450);
    pick(host, 1);
    pick(host, 1, Qt::NoModifier);
    until("muted tab wakes on a real click"sv, [&] { return host.current_tab() == beach && beach->is_loaded() && beach->view().url() == site.url("/beach"sv) && !beach->view().is_loading() && epoch_tab_muted(*beach); });
    EXPECT(picked(host).isEmpty() && !sea->is_loaded() && loads == 2);
    pick(host, 0);
    run(menu(host, 0), "Compare 2 tabs");
    until("picked tab offer consumed"sv, [&] {
        return host.tab_count() == 8 && host.current_tab()->is_loaded() && !host.view().is_loading()
            && host.view().url().serialize() == "about:compare"sv && !host.current_tab()->property("epochCompareOffer").isValid();
    });
    settle(470);
    save_test_window(host, "strip-compare");
    EXPECT(loads == 2 && !sea->is_loaded());
    host.current_tab()->request_close();
    until("selection sources retained"sv, [&] { return host.tab_count() == 7; });
    host.activate_tab(host.tab_index(beach));
    settle(360);
    pick(host, 0);
    run(menu(host, 0), "View side by side");
    auto pairs = epoch_split_slots(host);
    VERIFY(pairs.size() == 1);
    auto guide_view = guide->view().view_id();
    auto beach_view = beach->view().view_id();
    host.activate_tab(host.tab_index(pier));
    until("live survivor"sv, [&] { return pier->is_loaded() && !pier->view().is_loading() && pier->view().title() == "Coast /pier"sv; });
    host.activate_tab(host.tab_index(beach));
    settle(300);
    pick(host, host.tab_index(sea));
    EXPECT(picked(host).size() == 3);
    auto* moving = host.current_tab();
    auto left_id = host.tab_at(0)->session_tab_id();
    auto right_id = host.tab_at(1)->session_tab_id();
    EXPECT(host.tab_at(0) == beach && host.tab_at(1) == guide);
    run(menu(host, host.tab_index(sea)), "Move 3 tabs to new window");
    QPointer<BrowserWindow> next = qobject_cast<BrowserWindow*>(moving->window());
    VERIFY(next && next != &host && next->tab_count() == 3 && host.tab_count() == 4);
    EXPECT(next->current_tab() == moving && host.current_tab() == pier);
    EXPECT(!sea->is_loaded() && loads == 3 && beach->view().view_id() == beach_view && guide->view().view_id() == guide_view);
    EXPECT_EQ(epoch_split_slots(*next).serialized(), pairs.serialized());
    EXPECT_EQ(epoch_group_slots(*next).serialized(), groups.serialized());
    dbgln("Selection: three moves to a fresh window retained the live split, group and sleeping third tab. Source remained open on the already-loaded page.");
    settle(210);
    pick(*next, next->tab_index(sea));
    auto& held = menu(*next, next->tab_index(sea));
    defer(*next, "/new"sv, "New return");
    run(held, "Pin 3 tabs");
    EXPECT_EQ(next->pinned_tab_count(), 0);
    auto* back = next->tab_at(3);
    next->activate_tab(3);
    until("new peer survivor"sv, [&] { return back->is_loaded() && back->view().title() == "Coast /new"sv && !back->view().is_loading(); });
    next->activate_tab(next->tab_index(beach));
    settle(220);
    pick(*next, next->tab_index(sea));
    EXPECT(!sea->is_loaded() && next->current_tab() == beach);
    auto& peers = menu(*next, next->tab_index(sea));
    EXPECT(!sea->is_loaded() && next->current_tab() == beach);
    auto* move = visible_action(peers, "Move 3 tabs to window");
    VERIFY(move && move->menu() && move->menu()->actions().size() == 1);
    // Current-index changes while removing earlier rows should never
    // switch to a pane being moved, even transiently, or wake a neighbour.
    auto leaving = QObject::connect(&next->tab_widget(), &TabWidget::current_tab_changed, next.data(), [&](int index) {
        EXPECT(next->tab_at(index) == back && next->current_tab() == back);
    });
    move->menu()->actions().first()->trigger();
    peers.close();
    settle(300);
    QObject::disconnect(leaving);
    EXPECT(next->current_tab() == back && next->tab_count() == 1);
    EXPECT(host.tab_count() == 7 && host.current_tab() == beach && host.tab_at(6) == sea);
    EXPECT(epoch_group_slots(host).size() == 1 && epoch_split_slots(host).size() == 1);
    EXPECT(!sea->is_loaded() && loads == 4);
    delete next.data();
    host.activateWindow();
    app.set_active_window(host);
    settle(190);
    EXPECT_EQ(host.tab_at(4)->session_tab_id(), left_id);
    EXPECT_EQ(host.tab_at(5)->session_tab_id(), right_id);
    auto third = sea->session_tab_id();
    pick(host, host.tab_index(sea));
    run(menu(host, host.tab_index(beach)), "Close 3 tabs");
    until("selection closed"sv, [&] { return host.tab_count() == 4 && host.current_tab() == pier; });
    EXPECT_EQ(loads, 4);
    app.reopen_recently_closed_tab_action()->trigger();
    until("closed set reopened"sv, [&] { return host.tab_count() == 7 && epoch_split_slots(host).size() == 1 && epoch_group_slots(host).size() == 1; });
    EXPECT_EQ(host.tab_at(4)->session_tab_id(), left_id);
    EXPECT_EQ(host.tab_at(5)->session_tab_id(), right_id);
    EXPECT_EQ(host.tab_at(6)->session_tab_id(), third);
    until("split awake"sv, [&] { return loads >= 6 && !host.tab_at(4)->is_loading() && !host.tab_at(5)->is_loading(); });
    EXPECT(!host.tab_at(6)->is_loaded() && loads == 6);
    dbgln("Selection: existing window, stale menu, active batch close and single Cmd+Shift+T retained IDs. Only the two live split panes reloaded.");

    auto& editor = host.new_tab_from_url(site.url("/edit"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until("editor"sv, [&] { return editor.view().title() == "Field notes"sv && !editor.view().is_loading(); });
    editor.view().setFocus();
    click(editor.view(), { 22, 18 });
    until("dirty editor"sv, [&] { return editor.view().title() == "Edited"sv && editor.view().needs_beforeunload_check(); });
    settle(220);
    pick(host, host.tab_index(tide));
    run(menu(host, host.tab_index(tide)), "Close 2 tabs");
    auto stay = [&]() -> QPushButton* {
        for (auto* button : host.findChildren<QPushButton*>()) {
            if (button->text() == "Stay" && button->isVisible())
                return button;
        }
        return nullptr;
    };
    until("choose to keep the selection"sv, [&] { return stay() != nullptr; });
    stay()->click();
    settle(180);
    EXPECT(host.current_tab() == &editor && host.tab_count() == 8 && !tide->is_loaded() && loads == 7);
    auto& guest = open("/private"sv, WebView::IsPrivate::Yes);
    defer(guest, "/guest-1"sv, "Unopened");
    defer(guest, "/guest-2"sv, "Unopened");
    settle(260);
    pick(guest, 1);
    auto& safe = menu(guest, 1);
    for (auto* action : safe.actions()) {
        if (!action->isSeparator())
            EXPECT(action->text() == "Pin 2 tabs" || action->text() == "Mute 2 tabs" || action->text() == "Close 2 tabs");
    }
    run(safe, "Close 2 tabs");
    until("one private tab"sv, [&] { return guest.tab_count() == 1 && guest.view().title() == "Coast /guest-2"sv; });
    EXPECT(!bookmarks.is_bookmarked(site.url("/private"sv)));
    delete &guest;
    delete &host;
    settle(180);
}

}
