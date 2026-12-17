/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/ClosedTabs.h>
#include <Epoch/TabGroups.h>
#include <QAction>
#include <QDialog>
#include <QListWidget>
#include <QPushButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

void check_closed_tabs(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        if (path == "/editor"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Photo editor</title><button onclick='document.title=\"Changed\"'>Change</button><script>window.onbeforeunload=()=>true;</script>");
        return ByteString::formatted("<!doctype html><link rel=icon href=data:,><title>Atlas {}</title><article>{}</article>", path, path);
    });
    auto& host = app.new_window({ site.url("/start"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 820);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("start at map"sv, [&] { return host.view().title() == "Atlas /start"sv && !host.view().is_loading(); });
    auto* original = host.current_tab();
    auto defer = [&](StringView page) -> Tab* { return &host.create_deferred_tab(site.url(page), BrowserWindow::TabLocation::end()); };
    auto* first = defer("/water"sv);
    auto* survivor = defer("/pier"sv);
    auto& editor = host.new_tab_from_url(site.url("/editor"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until("editor"sv, [&] { return host.view().title() == "Photo editor"sv && !host.view().is_loading(); });
    editor.view().setFocus();
    click(editor.view(), { 22, 18 });
    until("edit before leaving"sv, [&] { return editor.view().title() == "Changed"sv && editor.view().needs_beforeunload_check(); });
    auto* second = defer("/water"sv);
    auto first_id = first->session_tab_id();
    auto second_id = second->session_tab_id();
    auto editor_id = editor.session_tab_id();
    host.activate_tab(0);
    VERIFY(epoch_group_action(host, "new"sv, MUST(JsonValue::from_string(R"({"selected":[1,2],"name":"Tidal charts","color":4})"sv)).as_object()).isEmpty());
    auto tap = [&](QString const& text) -> QPushButton* {
        for (auto* candidate : host.findChildren<QPushButton*>()) {
            if (candidate->text() == text && candidate->isVisible())
                return candidate;
        }
        return nullptr;
    };
    auto review = [&] {
        VERIFY(host.current_tab() == original);
        EXPECT(handle_epoch_command(host.view(), "/close right"sv));
        auto* panel = host.findChild<QDialog*>("epochReviewClose");
        VERIFY(panel && panel->isVisible());
        auto* list = panel->findChild<QListWidget*>();
        VERIFY(list && list->count() == 4);
        list->item(1)->setCheckState(Qt::Unchecked);
        auto* close = tap("Close 3 tabs");
        VERIFY(close);
        close->click();
        until("preflight"sv, [&] { return tap("Stay") && tap("Leave"); });
        EXPECT(host.current_tab() == &editor);
        EXPECT(!first->is_loaded() && !second->is_loaded() && !survivor->is_loaded());
    };
    auto kept = [&] {
        until("selection kept"sv, [&] { return host.current_tab() == original && !host.findChild<QObject*>("epochClosingSelection"); });
        EXPECT_EQ(host.tab_count(), 5);
        EXPECT(!host.session().has_closed_units());
        EXPECT_EQ(loads, 2);
    };
    review();
    tap("Stay")->click();
    kept();
    auto* db = host.session().epoch_layouts()->db;
    MUST(db->execute_raw("CREATE TRIGGER FailArchive BEFORE INSERT ON EpochSessionLayouts WHEN NEW.window_id <> 1 BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
    review();
    tap("Leave")->click();
    kept();
    MUST(db->execute_raw("DROP TRIGGER FailArchive;"sv));
    review();
    tap("Leave")->click();
    until("only the chosen tabs"sv, [&] { return host.tab_count() == 2 && !host.findChild<QObject*>("epochClosingSelection"); });
    EXPECT_EQ(host.tab_at(1), survivor);
    EXPECT_EQ(host.current_tab(), original);
    EXPECT_EQ(loads, 2);
    auto closed = EpochClosedTabs::preview(host.session(), {});
    VERIFY(closed.has_value() && closed->tabs.size() == 3);
    defer("/newer"sv);
    host.request_to_close_tab(2);
    settle(100);
    EXPECT(!EpochClosedTabs::preview(host.session(), {}).has_value());
    EXPECT(EpochClosedTabs::preview(host.session(), closed->unit).has_value());
    EXPECT(handle_epoch_command(host.view(), "/reopen"sv));
    until("latest singleton"sv, [&] { return host.view().title() == "Atlas /newer"sv && !host.view().is_loading(); });
    auto* extra = host.current_tab();
    auto reopen = [&] {
        auto* undo = app.reopen_recently_closed_tab_action();
        VERIFY(undo && undo->isEnabled());
        undo->trigger();
        settle(120);
    };
    MUST(db->execute_raw("CREATE TRIGGER FailUndo BEFORE DELETE ON Sessions BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
    reopen();
    EXPECT_EQ(host.tab_count(), 3);
    EXPECT(EpochClosedTabs::preview(host.session(), {}).has_value());
    MUST(db->execute_raw("DROP TRIGGER FailUndo;"sv));
    reopen();
    until("original first restored"sv, [&] { return host.tab_count() == 6 && host.view().title() == "Atlas /water"sv && !host.view().is_loading(); });
    EXPECT_EQ(host.tab_at(0), original);
    EXPECT_EQ(host.tab_at(1)->session_tab_id(), first_id);
    EXPECT_EQ(host.tab_at(2), survivor);
    EXPECT_EQ(host.tab_at(3)->session_tab_id(), editor_id);
    EXPECT_EQ(host.tab_at(4)->session_tab_id(), second_id);
    EXPECT_EQ(host.tab_at(5), extra);
    EXPECT(host.current_tab() == host.tab_at(1));
    EXPECT(!host.tab_at(2)->is_loaded() && !host.tab_at(3)->is_loaded() && !host.tab_at(4)->is_loaded());
    EXPECT_EQ(loads, 4);
    EXPECT(!host.session().has_closed_units());
    auto groups = epoch_group_slots(host);
    VERIFY(groups.size() == 1);
    EXPECT_EQ(groups[0].as_object().get_array("slots"sv)->serialized(), "[1,2]"sv);
    host.activate_tab(3);
    until("editor restored on demand"sv, [&] { return host.view().title() == "Photo editor"sv && !host.view().is_loading(); });
    EXPECT_EQ(loads, 5);
    EXPECT(!host.tab_at(4)->is_loaded() && !survivor->is_loaded());
    dbgln("Undo close: Stay and failed writes kept the entire selection. Leave, newer single, retry, original IDs, duplicate address, group, order and lazy activation passed.");
    delete &host;
    settle(120);
}

}
