/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CommandSuggestions.h>
#include <Epoch/Snooze/Queue.h>
#include <Epoch/Spaces.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QAbstractButton>
#include <QDateTimeEdit>
#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>

namespace Ladybird {

void check_snooze(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([](StringView path) {
        if (path == "/edit"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Quick draft</title><input oninput='document.title=\"Edited form\"'>");
        if (path == "/protected"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Harbour club</title><input type=password>");
        if (path == "/prompt"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>Photo editor</title><button onclick='document.title=\"Changed\"'>Change</button><script>window.onbeforeunload=()=>true;</script>");
        auto title = path == "/bay"sv ? "Coastal swimming"sv : path == "/tides"sv ? "Tides and sunrise"sv
                                                                                  : "Map of the headland"sv;
        return ByteString::formatted("<!doctype html><link rel=icon href=data:,><title>{}</title><h1>{}</h1>", title, title);
    });
    site.on_request = [&](StringView path, StringView) {if(path!="/favicon.ico"sv)++loads; };
    auto& host = app.new_window({ site.url("/bay"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1200, 820);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("start page"sv, [&] { return host.view().title() == "Coastal swimming"sv && !host.view().is_loading(); });
    auto* original = host.current_tab();
    auto add = [&](StringView path) {
        auto url = site.url(path);
        auto& next = host.new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        until(path, [&] { return host.current_tab() == &next && next.view().url() == url && !next.is_loading() && !next.view().is_loading(); });
        settle(120);
        return &next;
    };
    add("/tides"sv);
    auto draft = Epoch::answer("spaces:preview"sv, epoch_window_tabs(host));
    auto save = MUST(JsonValue::from_string(R"({"name":"Coast","color":"moss","keep":[0,1],"focus":0})"sv)).as_object();
    save.set("draft"sv, draft->as_object().get_string("draft"sv).value());
    auto saved = Epoch::answer("spaces:save"sv, move(save));
    restore_epoch_space(host, saved->as_object().get_object("space"sv)->get_string("revision"sv).value());
    VERIFY(host.property("epochSpaceId").toString().size() == 32);
    auto list = [&] {
        auto reply = Snooze::request("snooze:list"sv);
        VERIFY(reply.get_bool("ok"sv) == true);
        return JsonArray(*reply.get_array("items"sv));
    };
    auto button = [](QDialog* sheet, char const* id) {
        auto* child = sheet->findChild<QAbstractButton*>(id);
        VERIFY(child && child->isVisible() && child->isEnabled());
        child->click();
    };
    auto picker = [&] {
        auto* panel = host.findChild<QDialog*>("epochSnooze");
        VERIFY(panel && panel->isVisible());
        return panel;
    };
    auto manager = [&] {
        auto* panel = host.findChild<QDialog*>("epochSnoozed");
        VERIFY(panel && panel->isVisible());
        return panel;
    };
    auto choose = [&] {
        // A tab can still count as loading just after its page has finished, and a loading tab is refused.
        until("tab ready to snooze"sv, [&] { return Snooze::can_snooze(*host.current_tab()); });
        VERIFY(handle_epoch_command(host.view(), "/snooze"sv));
        settle(70);
        return picker();
    };
    auto manage = [&] {
        VERIFY(handle_epoch_command(host.view(), "/snoozed"sv));
        settle(80);
        return manager();
    };
    auto* clock = choose();
    capture(*clock, "snooze");
    button(clock, "epochSnoozeSave");
    until("close with saved result"sv, [&] { return host.tab_count() == 1; });
    settle(80);
    EXPECT_EQ(host.current_tab(), original);
    VERIFY(list().size() == 1);
    auto& quiet = host.create_deferred_tab(site.url("/map"sv), BrowserWindow::TabLocation::end(), "Map of the headland");
    auto* action = quiet.findChild<QAction*>("epochSnoozeAction");
    VERIFY(action);
    action->trigger();
    settle(100);
    button(picker(), "epochSnoozeCustom");
    auto* when = picker()->findChild<QDateTimeEdit*>("epochSnoozeDate");
    VERIFY(when && when->isVisible());
    when->setDateTime(QDateTime::currentDateTime().addDays(-1));
    button(picker(), "epochSnoozeSave");
    EXPECT(picker()->isVisible());
    EXPECT(picker()->findChild<QLabel*>("problem"));
    EXPECT(!quiet.is_loaded());
    when->setDateTime(QDateTime::currentDateTime().addDays(2));
    settle(90);
    EXPECT(!picker()->findChild<QLabel*>("problem"));
    capture(*picker(), "snooze-custom");
    button(picker(), "epochSnoozeSave");
    settle(120);
    EXPECT_EQ(host.tab_count(), 1);
    EXPECT_EQ(loads, 2);
    VERIFY(list().size() == 2);
    auto* all = manage();
    capture(*all, "snoozed");
    auto* rows = all->findChild<QListWidget*>("epochSnoozedRows");
    VERIFY(rows && rows->count() == 2);
    rows->setCurrentRow(1);
    button(all, "epochChangeSnooze");
    settle(80);
    button(picker(), "epochSnoozeOption0");
    button(picker(), "epochSnoozeSave");
    settle(100);
    EXPECT(manager()->isVisible());
    EXPECT_EQ(list().size(), 2u);
    rows->setCurrentRow(rows->item(0)->text() == "Map of the headland" ? 0 : 1);
    button(all, "epochRemoveSnooze");
    EXPECT_EQ(list().size(), 2u);
    button(all, "epochRemoveSnooze");
    EXPECT_EQ(list().size(), 1u);
    button(all, "epochDoneSnooze");
    settle(80);

    // Accelerate this reminder using the same Rust transaction as Change
    // time. The real, single-shot native timer performs the delivery.
    auto& alternate = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    app.set_active_window(alternate);
    auto record = list().at(0).as_object();
    VERIFY(record.get_string("title"sv) == "Tides and sunrise"sv);
    auto due = static_cast<i64>(QDateTime::currentMSecsSinceEpoch() + 1600);
    record.set("at"sv, due);
    VERIFY(Snooze::request("snooze:change"sv, move(record)).get_bool("ok"sv) == true);
    Snooze::schedule();
    settle(650);
    EXPECT_EQ(host.tab_count(), 1);
    until("scheduled tab in Coast"sv, [&] { return host.tab_count() == 2; });
    auto late = QDateTime::currentMSecsSinceEpoch() - due;
    EXPECT(late >= 0);
    settle(300);
    EXPECT_EQ(host.current_tab(), original);
    EXPECT_EQ(alternate.tab_count(), 1);
    EXPECT(list().is_empty());
    VERIFY(!host.tab_at(1)->is_loaded());
    EXPECT_EQ(loads, 2);
    EXPECT_EQ(host.tab_at(1)->url(), site.url("/tides"sv));
    EXPECT(host.tab_at(1)->title() == "Tides and sunrise");
    dbgln("Snoozed: due in original Space +{} ms, still 2 requests after two closes and one return", late);
    app.set_active_window(host);
    host.activate_tab(1);
    until("manual wake"sv, [&] { return host.view().title() == "Tides and sunrise"sv && !host.view().is_loading(); });
    EXPECT_EQ(loads, 3);
    button(choose(), "epochSnoozeSave");
    until("snoozed again"sv, [&] { return host.tab_count() == 1; });
    settle(90);
    button(manage(), "epochOpenSnooze");
    until("opened early"sv, [&] { return host.view().title() == "Tides and sunrise"sv && !host.view().is_loading(); });
    EXPECT_EQ(loads, 4);
    EXPECT(list().is_empty());
    settle(120);

    auto* sensitive = add("/protected"sv);
    button(choose(), "epochSnoozeSave");
    until("sensitive refusal"sv, [&] { return !sensitive->findChild<QObject*>("epochPendingSnooze"); });
    EXPECT_EQ(host.current_tab(), sensitive);
    EXPECT(list().is_empty());
    settle(100);
    auto* edit = add("/edit"sv);
    edit->view().setFocus();
    click(edit->view(), QPointF(22, 18));
    settle(100);
    QKeyEvent keyDown(QEvent::KeyPress, Qt::Key_G, Qt::NoModifier, "g");
    QKeyEvent keyUp(QEvent::KeyRelease, Qt::Key_G, Qt::NoModifier, "g");
    QApplication::sendEvent(&edit->view(), &keyDown);
    QApplication::sendEvent(&edit->view(), &keyUp);
    until("edited page"sv, [&] { return edit->view().title() == "Edited form"sv; });
    settle(80);
    button(choose(), "epochSnoozeSave");
    until("edited refusal"sv, [&] { return !edit->findChild<QObject*>("epochPendingSnooze"); });
    EXPECT_EQ(host.current_tab(), edit);
    EXPECT(list().is_empty());
    settle(100);

    auto* prompt = add("/prompt"sv);
    prompt->view().setFocus();
    click(prompt->view(), QPointF(22, 18));
    until("activation"sv, [&] { return prompt->view().title() == "Changed"sv; });
    settle(110);
    auto prompt_button = [&](QString const& name) -> QPushButton* {
        for (auto* candidate : host.findChildren<QPushButton*>()) {
            if (candidate->text() == name && candidate->isVisible())
                return candidate;
        }
        return nullptr;
    };
    button(choose(), "epochSnoozeSave");
    until("Stay before closing"sv, [&] { return prompt_button("Stay") != nullptr; });
    EXPECT(list().is_empty());
    prompt_button("Stay")->click();
    settle(200);
    EXPECT_EQ(host.current_tab(), prompt);
    EXPECT(list().is_empty());
    EXPECT(!prompt->findChild<QObject*>("epochPendingSnooze"));
    button(choose(), "epochSnoozeSave");
    until("Leave before closing"sv, [&] { return prompt_button("Leave") != nullptr; });
    prompt_button("Leave")->click();
    until("approved closure"sv, [&] { return host.tab_index(prompt) < 0; });
    EXPECT_EQ(list().size(), 1u);
    settle(100);
    auto& guest = app.new_window({ site.url("/bay"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    until("private"sv, [&] { return guest.view().title() == "Coastal swimming"sv && !guest.view().is_loading(); });
    EXPECT(Epoch::command_suggestions("/snooze"_string, 6, WebView::IsPrivate::Yes)->is_empty());
    EXPECT(handle_epoch_command(guest.view(), "/snooze"sv));
    EXPECT(handle_epoch_command(guest.view(), "/snoozed"sv));
    EXPECT(!guest.findChild<QDialog*>("epochSnooze"));
    EXPECT(!guest.findChild<QDialog*>("epochSnoozed"));
    EXPECT(!Snooze::can_snooze(*guest.current_tab()));
    EXPECT_EQ(guest.tab_count(), 1);
    EXPECT_EQ(list().size(), 1u);
    dbgln("Snoozed: time changes and removal, manual return, form edits, password fields, both beforeunload decisions and private isolation");
}

}
