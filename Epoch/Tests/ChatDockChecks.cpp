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
#include <LibCore/Promise.h>
#include <QAction>
#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QToolButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

void check_expanding_chat(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        return ByteString(R"html(<!doctype html><link rel=icon href=data:,><title>Seabirds</title>
            <style>body{background:#f8f6f1;color:#2d3837;max-width:29em;margin:4em auto;font:18px/1.6 Georgia}h1{font-size:44px;line-height:1.1}h4{letter-spacing:.15em;font:600 12px system-ui;color:#97592b}</style>
            <article><h4>FIELD GUIDE &nbsp; / &nbsp; THE ATLANTIC</h4><h1>Small islands, full skies</h1>
            <p>Every spring the northern gannets return to their breeding grounds on the cliffs. Loose groups wheel over the water, looking for a shoal of fish.</p>
            <p>Watch the tip of a diving bird's wing. Just before the plunge, it folds back against the body.</p></article>)html");
    });
    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);
    auto& host = app.new_window({ site.url("/gannets"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("start at field guide"sv, [&] { return host.view().title() == "Seabirds"sv && !host.view().is_loading(); });
    QPointer<Tab> first = host.current_tab();
    VERIFY(handle_epoch_command(host.view(), "/ask When do the gannets return?"sv));
    QPointer<QWidget> dock;
    until("show Chat desk"sv, [&] {
        dock = first->findChild<QWidget*>("EpochChatDock");
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> panel = dock->findChild<WebContentView*>();
    auto* expand = dock->findChild<QToolButton*>("epochExpandChat");
    VERIFY(panel && expand);
    until("chat ready in its dock"sv, [&] {
        return !panel->is_loading() && panel->url() == URL::URL::about("chat"sv) && panel->title() == "Chat"sv;
    });
    settle(220);
    // Starts narrow; dragging the left edge resizes it and a double-click restores the default.
    auto* grip = dock->findChild<QWidget*>("epochChatDockGrip");
    VERIFY(grip);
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
    EXPECT_EQ(Application::settings().tab_settings().chat_panel_width.value_or(0), 440);
    drag(QEvent::MouseButtonPress, 440);
    drag(QEvent::MouseMove, 1400);
    EXPECT_EQ(dock->width(), 320);
    drag(QEvent::MouseButtonDblClick, 440);
    EXPECT_EQ(dock->width(), 380);
    EXPECT_EQ(Application::settings().tab_settings().chat_panel_width.value_or(0), 380);
    auto selected = [&]() {
        Optional<ByteString> text;
        panel->selected_text()->when_resolved([&](auto& value) { text = value; });
        until("read test selection"sv, [&] { return text.has_value(); });
        return text.release_value();
    };
    auto select_question = [&] {
        panel->setFocus();
        click(*panel, { panel->width() * .52, panel->height() - 116. });
        settle(70);
        panel->select_all();
        settle(90);
        return selected();
    };
    auto question = select_question();
    save_test_window(host, "move-dock", panel);
    auto corner = dock->grab().toImage().pixelColor(6, 6);
    EXPECT(corner.alpha() == 255 && corner.lightness() > 0);
    EXPECT_EQ(question, "When do the gannets return?"sv);
    auto id = panel->view_id();
    auto pid = panel->web_content_pid();
    auto width = panel->width();
    QElapsedTimer timer;
    timer.start();
    expand->click();
    auto elapsed = timer.elapsed();
    until("moving the same chat into a tab"sv, [&] { return host.tab_count() == 2 && panel && &host.view() == panel && panel->width() > width && panel->isVisible(); });
    settle(220);
    VERIFY(!dock && panel && &host.view() == panel && host.tab_index(first) == 0);
    EXPECT_EQ(panel->url().serialize(), "about:chat"sv);
    EXPECT_EQ(panel->web_content_pid(), pid);
    EXPECT_EQ(panel->view_id(), id);
    EXPECT_EQ(host.current_tab()->title(), QString("Chat"));
    EXPECT(host.current_tab()->session_tab_id().has_value());
    EXPECT(!host.current_tab()->location_edit().text().contains("context="));
    save_test_window(host, "move-expanded");
    EXPECT_EQ(selected(), "When do the gannets return?"sv);
    auto* moved = host.current_tab();
    host.activate_tab(0);
    EXPECT(!first->findChild<QWidget*>("EpochChatDock"));
    EXPECT(handle_epoch_command(host.view(), "/close"sv));
    until("close original source"sv, [&] { return host.tab_count() == 1 && host.current_tab() == moved; });
    settle(200);
    VERIFY(!first && panel && &host.view() == panel);
    EXPECT_EQ(select_question(), "When do the gannets return?"sv);
    EXPECT_EQ(loads, 1);
    dbgln("Move Chat to tab took {} ms. Source requests: {}", elapsed, loads);
    auto& guide = host.new_tab_from_url(site.url("/sea"sv), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
    until("second local guide"sv, [&] { return host.view().title() == "Seabirds"sv && !host.view().is_loading(); });
    auto& sleeper = host.create_deferred_tab(site.url("/sleeping"sv), BrowserWindow::TabLocation::end(), "Unopened article");
    yes("docs:create"sv, R"({"title":"Evening count","markdown":"Seventeen pairs returned to the east ledge."})"sv);
    yes("docs:create"sv, R"({"title":"Keep this local","markdown":"Unselected field note."})"sv);
    yes("reading:capture"sv, R"({"title":"Atlantic migration","url":"https://islands.test/north","capture":"{\"url\":\"https://islands.test/north\",\"blocks\":[[1,\"text\",\"The biggest colonies are on offshore islands.\"]]}"})"sv);
    VERIFY(handle_epoch_command(guide.view(), "/panel"sv));
    dock = guide.findChild<QWidget*>("EpochChatDock");
    VERIFY(dock);
    panel = dock->findChild<WebContentView*>();
    until("idle chat panel"sv, [&] { return panel && panel->title() == "Chat"sv && !panel->is_loading(); });
    settle(220);
    save_test_window(host, "sources-panel", panel);
    QPointer<QDialog> dialog;
    QListWidget* rows = nullptr;
    auto open = [&](WebContentView& view, double x, double bottom) {
        click(view, { x, view.height() - bottom });
        until("open native picker by clicking @ in Chat"sv, [&] {
            dialog = host.findChild<QDialog*>("epochChatSources");
            if (!dialog)
                return false;
            rows = dialog->findChild<QListWidget*>("chatSourceRows");
            return rows && rows->isVisible() && rows->count() == 4;
        });
        EXPECT(rows->findItems("Unopened article", Qt::MatchExactly).isEmpty());
    };
    auto toggle = [&](QString const& name) {
        auto found = rows->findItems(name, Qt::MatchExactly);
        VERIFY(found.size() == 1);
        auto* row = found.at(0);
        rows->scrollToItem(row);
        click(*rows->viewport(), rows->visualItemRect(row).center());
    };
    open(*panel, 30, 60);
    auto* clear = dialog->findChild<QPushButton*>("clearSources");
    auto* review = dialog->findChild<QPushButton*>("reviewSources");
    auto* search = dialog->findChild<QLineEdit*>("sourceSearch");
    VERIFY(clear && review && search && !review->isEnabled());
    toggle("Keep this local");
    clear->click();
    EXPECT(!review->isEnabled());
    toggle("Seabirds");
    dialog->findChild<QPushButton*>("source_note")->click();
    EXPECT_EQ(rows->count(), 2);
    search->setText("evening");
    until("find a note by its name"sv, [&] { return rows->count() == 1; });
    toggle("Evening count");
    search->clear();
    dialog->findChild<QPushButton*>("source_all")->click();
    toggle("Atlantic migration");
    EXPECT(dialog->findChild<QLabel*>("sourceCount")->text().startsWith("3 of 6"));
    VERIFY(review->isEnabled());
    settle(90);
    capture(*dialog, "sources-chosen");
    review->click();
    until("prepared preview in native Chat"sv, [&] { return !dialog; });
    settle(300);
    save_test_window(host, "sources-review", panel);
    auto* promote = dock->findChild<QToolButton*>("epochExpandChat");
    promote->click();
    until("move Chat with its new document-bound preview"sv, [&] { return &host.view() == panel && panel->isVisible(); });
    settle(200);
    EXPECT(!dock);
    save_test_window(host, "sources-review-wide");
    click(*panel, { 552, 205 });
    settle(80);
    panel->select_all();
    settle(120);
    auto page = selected();
    EXPECT(page.contains("gannets"sv) && page.contains("Seventeen pairs"sv) && page.contains("offshore islands"sv));
    EXPECT(!page.contains("Unselected field"sv) && !page.contains("Evening count"sv));
    EXPECT(page.contains("3 sources"sv));
    click(*panel, { 1060, panel->height() - 201. });
    settle(220);
    save_test_window(host, "sources-attached");
    click(*panel, { 552, 205 });
    settle(80);
    panel->select_all();
    settle(90);
    auto attached = selected();
    EXPECT(attached.contains("3 sources"sv) && !attached.contains("Seventeen pairs"sv));
    EXPECT(!attached.contains("Unselected field"sv) && !attached.contains("Review text"sv));
    EXPECT(!sleeper.is_loaded());
    EXPECT_EQ(loads, 2);
    // Nothing was sent. A different page with the same title cannot
    // silently replace the selected source while the picker is open.
    host.activate_tab(host.tab_index(&guide));
    VERIFY(handle_epoch_command(guide.view(), "/panel"sv));
    dock = guide.findChild<QWidget*>("EpochChatDock");
    VERIFY(dock);
    panel = dock->findChild<WebContentView*>();
    until("new chat surface"sv, [&] { return panel && panel->title() == "Chat"sv && !panel->is_loading(); });
    settle(230);
    open(*panel, 30, 60);
    toggle("Seabirds");
    auto other = site.url("/another-season"sv);
    guide.navigate(other);
    until("same title, different page"sv, [&] { return guide.url() == other && guide.title() == "Seabirds" && !guide.view().is_loading(); });
    VERIFY(dialog);
    dialog->findChild<QPushButton*>("reviewSources")->click();
    auto* count = dialog->findChild<QLabel*>("sourceCount");
    VERIFY(count && count->text().contains("tab changed"));
    EXPECT(!dialog->findChild<QPushButton*>("reviewSources")->isEnabled());
    EXPECT_EQ(loads, 3);
    dialog->reject();
    settle(150);
    VERIFY(!dialog);
    open(*panel, 30, 60);
    yes("chat:enable"sv, R"({"enabled":false})"sv);
    settle(220);
    EXPECT(!dialog && !dock);
    EXPECT(!sleeper.is_loaded());
    EXPECT_EQ(loads, 3);
    dbgln("Chat sources checked the dock, one tab, one note, one article, filtering, approval in a tab, stale selection, cancel, off and an untouched sleeping tab.");

    yes("chat:enable"sv, R"({"enabled":true})"sv);
    auto* tools_action = host.findChild<QAction*>("epochOpenTools");
    auto* chat_action = host.findChild<QAction*>("epochToggleChat");
    VERIFY(tools_action && chat_action);
    EXPECT_EQ(chat_action->text(), QStringLiteral("Chat"));
    EXPECT_EQ(chat_action->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    EXPECT_EQ(chat_action->toolTip(), QStringLiteral("Chat (%1)").arg(chat_action->shortcut().toString(QKeySequence::NativeText)));
    QToolButton* tools_button = nullptr;
    QToolButton* chat_button = nullptr;
    for (auto* button : host.findChildren<QToolButton*>()) {
        if (button->defaultAction() == tools_action)
            tools_button = button;
        else if (button->defaultAction() == chat_action)
            chat_button = button;
    }
    VERIFY(tools_button && chat_button && chat_button->isVisible() && !chat_button->icon().isNull());
    VERIFY(tools_button->parentWidget() == chat_button->parentWidget());
    auto* nav_layout = tools_button->parentWidget()->layout();
    VERIFY(nav_layout && nav_layout->indexOf(chat_button) == nav_layout->indexOf(tools_button) + 1);

    chat_button->click();
    until("open dock from Chat button"sv, [&] {
        dock = guide.findChild<QWidget*>("EpochChatDock");
        return dock && dock->isVisible();
    });
    panel = dock->findChild<WebContentView*>();
    VERIFY(panel);
    until("docked chat loaded"sv, [&] { return panel->title() == "Chat"sv && !panel->is_loading(); });
    for (auto* view : { &guide.view(), panel.data() }) {
        QKeyEvent override_event(QEvent::ShortcutOverride, Qt::Key_E, Qt::ControlModifier | Qt::ShiftModifier);
        QApplication::sendEvent(view, &override_event);
        EXPECT(!override_event.isAccepted());
    }
    chat_button->click();
    settle(80);
    VERIFY(dock.isNull());

    chat_action->trigger();
    until("open dock from Chat shortcut action"sv, [&] {
        dock = guide.findChild<QWidget*>("EpochChatDock");
        return dock && dock->isVisible();
    });
    chat_action->trigger();
    settle(80);
    VERIFY(dock.isNull());

    host.resize(760, 720);
    settle(120);
    auto tabs_before = host.tab_count();
    chat_button->click();
    until("narrow window opens chat in a tab"sv, [&] {
        return host.tab_count() == tabs_before + 1 && host.view().url() == URL::URL::about("chat"sv) && !host.view().is_loading();
    });
    EXPECT(!guide.findChild<QWidget*>("EpochChatDock"));

    auto& priv = app.new_window({ site.url("/private"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    until("private window ready"sv, [&] { return !priv.view().is_loading(); });
    EXPECT(!priv.findChild<QAction*>("epochToggleChat"));
    delete &priv;

    host.hide();
    delete &host;
}

}
