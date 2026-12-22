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
#include <Epoch/NotesDock.h>
#include <QAction>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QToolButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

void check_notes_dock(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    LocalPages site([&](StringView) {
        return ByteString("<!doctype html><link rel=icon href=data:,><title>Harbour</title><p>Field notes test page.</p>");
    });
    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    auto created = Epoch::answer("docs:create"sv, MUST(JsonValue::from_string(R"({"title":"Tide log","markdown":"High water at 08:15."})"sv)));
    VERIFY(created.has_value() && created->is_object() && created->as_object().get_bool("ok"sv) == true);
    auto note_id = created->as_object().get_object("doc"sv)->get_string("id"sv).value();

    auto& host = app.new_window({ site.url("/harbour"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("harbour page"sv, [&] { return host.view().title() == "Harbour"sv && !host.view().is_loading(); });
    QPointer<Tab> first = host.current_tab();

    auto* tools_action = host.findChild<QAction*>("epochOpenTools");
    auto* chat_action = host.findChild<QAction*>("epochToggleChat");
    auto* notes_action = host.findChild<QAction*>("epochToggleNotes");
    VERIFY(tools_action && chat_action && notes_action);
    EXPECT_EQ(notes_action->text(), QStringLiteral("Notes"));
    EXPECT_EQ(notes_action->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    EXPECT_EQ(notes_action->toolTip(), QStringLiteral("Notes (%1)").arg(notes_action->shortcut().toString(QKeySequence::NativeText)));

    QToolButton* tools_button = nullptr;
    QToolButton* chat_button = nullptr;
    QToolButton* notes_button = nullptr;
    for (auto* button : host.findChildren<QToolButton*>()) {
        if (button->defaultAction() == tools_action)
            tools_button = button;
        else if (button->defaultAction() == chat_action)
            chat_button = button;
        else if (button->defaultAction() == notes_action)
            notes_button = button;
    }
    VERIFY(tools_button && chat_button && notes_button && notes_button->isVisible() && !notes_button->icon().isNull());
    VERIFY(tools_button->parentWidget() == notes_button->parentWidget());
    auto* nav_layout = tools_button->parentWidget()->layout();
    VERIFY(nav_layout && nav_layout->indexOf(notes_button) == nav_layout->indexOf(chat_button) + 1);

    notes_button->click();
    QPointer<QWidget> dock;
    until("show Notes dock from toolbar"sv, [&] {
        dock = first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly);
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> panel = dock->findChild<WebContentView*>();
    auto* expand = dock->findChild<QToolButton*>("epochExpandNotes");
    auto* grip = dock->findChild<QWidget*>("epochNotesDockGrip");
    VERIFY(panel && expand && grip);
    until("notes ready in its dock"sv, [&] {
        return !panel->is_loading() && panel->url().serialize().contains("about:notes?panel=1"sv);
    });
    settle(240);

    for (auto* view : { &host.view(), panel.data() }) {
        QKeyEvent override_event(QEvent::ShortcutOverride, Qt::Key_J, Qt::ControlModifier | Qt::ShiftModifier);
        QApplication::sendEvent(view, &override_event);
        EXPECT(!override_event.isAccepted());
    }

    EXPECT_EQ(dock->width(), 380);
    auto drag = [&](QEvent::Type type, qreal x) {
        auto button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
        auto buttons = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
        QMouseEvent event(type, QPointF(2, 40), QPointF(x, 40), button, buttons, Qt::NoModifier);
        QApplication::sendEvent(grip, &event);
    };
    drag(QEvent::MouseButtonPress, 500);
    drag(QEvent::MouseMove, 440);
    drag(QEvent::MouseButtonRelease, 440);
    EXPECT_EQ(dock->width(), 440);
    EXPECT_EQ(Application::settings().tab_settings().notes_panel_width.value_or(0), 440);
    drag(QEvent::MouseButtonPress, 440);
    drag(QEvent::MouseMove, 1400);
    EXPECT_EQ(dock->width(), 320);
    drag(QEvent::MouseButtonDblClick, 440);
    EXPECT_EQ(dock->width(), 380);
    EXPECT_EQ(Application::settings().tab_settings().notes_panel_width.value_or(0), 380);
    EXPECT(host.view().width() >= 480);
    save_test_window(host, "notes-dock", panel);

    // Both panels can open together at 1280px while preserving >= 480px page width.
    VERIFY(handle_epoch_command(host.view(), "/panel"sv));
    QPointer<QWidget> chat_dock;
    until("show Chat dock beside Notes"sv, [&] {
        chat_dock = first->findChild<QWidget*>("EpochChatDock", Qt::FindDirectChildrenOnly);
        return chat_dock && chat_dock->isVisible();
    });
    QPointer<WebContentView> chat_panel = chat_dock->findChild<WebContentView*>();
    VERIFY(chat_panel);
    until("chat loaded beside notes"sv, [&] { return chat_panel->title() == "Chat"sv && !chat_panel->is_loading(); });
    settle(200);
    EXPECT(dock && dock->isVisible() && chat_dock && chat_dock->isVisible());
    EXPECT(host.view().width() >= 480);
    save_test_window(host, "notes-chat-coexist", panel, chat_panel);

    drag(QEvent::MouseButtonPress, 500);
    drag(QEvent::MouseMove, 100);
    drag(QEvent::MouseButtonRelease, 100);
    EXPECT(host.view().width() >= 480);
    EXPECT_EQ(chat_dock->width(), 320);
    drag(QEvent::MouseButtonDblClick, 440);
    EXPECT(host.view().width() >= 480);

    toggle_chat_dock(host.view());
    settle(80);
    VERIFY(chat_dock.isNull());
    EXPECT_EQ(dock->width(), 380);

    // Expanding moves Notes to a full tab and closes the dock.
    auto tabs_before = host.tab_count();
    expand->click();
    until("expand notes dock into full tab"sv, [&] {
        return host.tab_count() == tabs_before + 1 && host.view().url().serialize_path() == "notes"sv && !host.view().is_loading();
    });
    settle(80);
    EXPECT(!first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly));

    host.activate_tab(0);
    VERIFY(handle_epoch_command(host.view(), "/notes panel"sv));
    until("reopen notes dock via /notes panel"sv, [&] {
        dock = first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly);
        return dock && dock->isVisible();
    });

    // At 960px (< 1120px), opening one panel closes the other to keep the page >= 480px wide.
    host.resize(960, 720);
    settle(120);
    EXPECT(host.view().width() >= 480);
    open_chat_dock(host.view());
    settle(80);
    until("chat closes notes when too narrow for both"sv, [&] {
        chat_dock = first->findChild<QWidget*>("EpochChatDock", Qt::FindDirectChildrenOnly);
        return chat_dock && chat_dock->isVisible() && dock.isNull();
    });
    EXPECT(host.view().width() >= 480);

    notes_action->trigger();
    settle(80);
    until("notes closes chat when too narrow for both"sv, [&] {
        dock = first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly);
        return dock && dock->isVisible() && chat_dock.isNull();
    });
    EXPECT(host.view().width() >= 480);

    notes_action->trigger();
    settle(80);
    VERIFY(dock.isNull());

    // Closing right after typing saves the note first.
    auto note = [&] {
        JsonObject request;
        request.set("id"sv, note_id);
        return Epoch::answer("docs:get"sv, move(request))->as_object().get_object("doc"sv).value();
    };
    auto type_in_note = [&](QString const& text) {
        open_notes_dock(host.view(), note_id);
        dock = first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly);
        VERIFY(dock);
        panel = dock->findChild<WebContentView*>();
        until("note open in the panel"sv, [&] { return !panel->is_loading() && panel->url().serialize().contains(note_id.bytes_as_string_view()); });
        settle(400);
        panel->setFocus();
        click(*panel, { panel->width() * .5, 400. }); // The editor fills the middle of the panel.
        settle(80);
        for (QChar ch : text) {
            QKeyEvent down(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
            QKeyEvent up(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch));
            QApplication::sendEvent(panel, &down);
            QApplication::sendEvent(panel, &up);
        }
        settle(80);
    };
    type_in_note(QStringLiteral("dusk"));
    toggle_notes_dock(host.view());
    until("panel closes after saving"sv, [&] { return dock.isNull(); });
    EXPECT(note().get_string("markdown"sv)->contains("dusk"sv));

    // A note that cannot be saved keeps the panel open once, so its edits are not lost without a word.
    type_in_note(QStringLiteral("mine"));
    JsonObject elsewhere;
    elsewhere.set("id"sv, note_id);
    elsewhere.set("title"sv, "Changed elsewhere"_string);
    elsewhere.set("expected"sv, note().get("updatedAt"sv).value());
    VERIFY(Epoch::answer("docs:update"sv, move(elsewhere))->as_object().get_bool("ok"sv) == true);
    toggle_notes_dock(host.view());
    settle(900);
    EXPECT(dock && dock->isVisible());
    EXPECT(!note().get_string("markdown"sv)->contains("mine"sv));
    toggle_notes_dock(host.view());
    until("a second close discards the edits"sv, [&] { return dock.isNull(); });

    // Below 810px, opening Notes opens a tab instead of docking.
    host.resize(760, 720);
    settle(120);
    tabs_before = host.tab_count();
    notes_button->click();
    until("narrow window opens notes in a tab"sv, [&] {
        return host.tab_count() == tabs_before + 1 && host.view().url().serialize_path() == "notes"sv && !host.view().is_loading();
    });
    EXPECT(!first->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly));

    auto& priv = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    until("private window ready"sv, [&] { return !priv.view().is_loading(); });
    EXPECT(!priv.findChild<QAction*>("epochToggleNotes"));
    open_notes_dock(priv.view());
    EXPECT(!priv.current_tab()->findChild<QWidget*>("EpochNotesDock", Qt::FindDirectChildrenOnly));
    delete &priv;

    host.hide();
    delete &host;
}

}
