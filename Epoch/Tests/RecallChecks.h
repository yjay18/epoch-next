/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Recall.h>
#include <Epoch/RecallResults.h>
#include <LibWebView/HistoryStore.h>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>

namespace Ladybird {

static void check_recall(Application& app, URL::URL const& base)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == QStringLiteral("offscreen"));
    dbgln("Testing native Recall in a temporary profile, with a synthetic archive key");
    auto& loop = Core::EventLoop::current();
    auto until = [&](auto condition) {
        QTimer limit;
        bool timeout = false;
        limit.setSingleShot(true);
        QObject::connect(&limit, &QTimer::timeout, &limit, [&] { timeout = true; });
        limit.start(4500);
        loop.spin_until([&] { return timeout || condition(); });
        VERIFY(!timeout);
    };
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
    };
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    auto address = URL::Parser::basic_parse(MUST(String::formatted("{}?recall", base.serialize()))).value();
    auto other = URL::Parser::basic_parse(MUST(String::formatted("{}?place=kelp", base.serialize()))).value();
    auto& host = app.new_window({ address }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    // The dwell run needs a window the offscreen Qt platform can focus.
    // No Cocoa window is created. The platform assertion above is mandatory.
    host.setAttribute(Qt::WA_DontShowOnScreen, !qEnvironmentVariableIsSet("EPOCH_RECALL_DWELL"));
    host.resize(1180, 740);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until([&] { return host.view().title() == "Where the kelp grows"sv && !host.view().is_loading(); });
    auto* original = host.current_tab();
    auto& asleep = host.create_deferred_tab(other, BrowserWindow::TabLocation::after_current_tab(), "The kelp forest");
    VERIFY(!asleep.is_loaded());
    Application::history_store().record_visit(URL::Parser::basic_parse("https://field.example.org/ocean"sv).value(), "Azores kelp habitats"_string);
    auto note = Epoch::answer("docs:create"sv, MUST(JsonValue::from_string(R"({"title":"Autumn survey","markdown":"Sketch the kelp canopy from the harbour wall before the tide turns."})"sv)));
    VERIFY(note.has_value() && note->as_object().get_bool("ok"sv).value_or(false));
    auto note_id = note->as_object().get_object("doc"sv)->get_string("id"sv).value();

    auto open = [&](StringView command) {
        VERIFY(handle_epoch_command(host.view(), command));
        auto* dialog = host.findChild<QDialog*>("epochRecallDialog");
        VERIFY(dialog);
        until([&] { return dialog->findChild<QPushButton*>("epochRecallOptions")->isEnabled(); });
        return dialog;
    };
    auto dismiss = [&](QDialog& dialog) {
        dialog.reject();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        settle(40);
    };
    auto* dialog = open("/recall Where did I read about kelp?"sv);
    auto* field = dialog->findChild<QLineEdit*>("epochRecallQuery");
    auto* rows = dialog->findChild<QListWidget*>("epochRecallResults");
    auto* filter = dialog->findChild<QComboBox*>("epochRecallFilter");
    VERIFY(rows && field && filter);
    until([&] { return rows->count() == 4; });
    EXPECT(field->text() == "Where did I read about kelp?");
    EXPECT_EQ(host.view().url(), address);
    EXPECT(!asleep.is_loaded());
    dialog->findChild<QPushButton*>("epochRecallOptions")->click();
    auto* unlock = dialog->findChild<QPushButton*>("epochRecallUnlock");
    VERIFY(unlock && unlock->isVisible() && !unlock->isEnabled());
    if (!path.isEmpty())
        EXPECT(dialog->grab().save(path + "/recall-off.png"));
    dismiss(*dialog);

    auto job = [](StringView op) {
        JsonObject data;
        data.set("owner"sv, 950u);
        data.set("op"sv, op);
        return data;
    };
    auto answer = [&](JsonObject request, u64 ticket = 0) {
        Optional<JsonObject> response;
        auto receive = [&](JsonObject const& data) { response = data; };
        if (ticket)
            Recall::poll(ticket, move(receive));
        else
            Recall::submit(move(request), move(receive));
        until([&] { return response.has_value(); });
        VERIFY(response->get_bool("ok"sv).value_or(false));
        return response.release_value();
    };
    auto status = answer(job("open"sv));
    VERIFY(status.get_string("state"sv) == "off"sv);
    Array<u8, 32> bytes {};
    bytes[4] = 141;
    auto ticket = Epoch::unlock_recall(status.get_string("slot"sv).value(), bytes.span(), true, 950);
    VERIFY(ticket != 0);
    status = answer({}, ticket);
    VERIFY(status.get_string("state"sv) == "unlocked"sv);
    JsonObject page;
    page.set("url"sv, address.serialize());
    page.set("title"sv, "Where the kelp grows"sv);
    auto policy = Epoch::answer("recall:allowed"sv, page)->get_u64().value_or(0);
    VERIFY(policy);
    if (qEnvironmentVariableIsSet("EPOCH_RECALL_DWELL")) {
        host.activateWindow();
        settle(100);
        dbgln("Recall dwell test, host active {}, Qt state {}", QApplication::activeWindow() == &host, static_cast<int>(QGuiApplication::applicationState()));
        VERIFY(QApplication::activeWindow() == &host);
        Recall::watch(true);
        settle(20'800);
    } else {
        bool finished = false;
        host.view().request_epoch_article()->when_resolved([&](String const& capture) {
            EXPECT(!capture.contains("secretdraft"sv));
            EXPECT(!capture.contains("hiddenplant"sv));
            page.set("op"sv, "capture"sv);
            page.set("generation"sv, policy);
            page.set("capture"sv, capture);
            finished = true;
        });
        until([&] { return finished; });
        VERIFY(answer(page).get_bool("saved"sv).value_or(false));
    }
    auto query = job("query"sv);
    query.set("text"sv, "anemones"sv);
    auto found = answer(query);
    VERIFY(found.get_array("items"sv)->size() == 1);
    EXPECT(!found.serialized().contains("hiddenplant"sv));
    EXPECT(!found.serialized().contains("secretdraft"sv));
    (void)answer(job("close"sv));

    dialog = open("/recall kelp"sv);
    field = dialog->findChild<QLineEdit*>("epochRecallQuery");
    filter = dialog->findChild<QComboBox*>("epochRecallFilter");
    rows = dialog->findChild<QListWidget*>("epochRecallResults");
    until([&] { return rows->count() == 4; });
    QSet<QString> urls;
    for (int i = 0; i < rows->count(); ++i) {
        auto url = rows->item(i)->data(Recall::Address).toString();
        if (!url.isEmpty()) {
            EXPECT(!urls.contains(url));
            urls.insert(url);
        }
    }
    EXPECT_EQ(urls.size(), 3);
    settle(80);
    if (!path.isEmpty())
        EXPECT(dialog->grab().save(path + "/recall.png"));
    EXPECT(!asleep.is_loaded());
    auto* options = dialog->findChild<QPushButton*>("epochRecallOptions");
    options->click();
    auto* pause = dialog->findChild<QCheckBox*>();
    auto* apply = dialog->findChild<QPushButton*>("epochRecallApply");
    VERIFY(pause && apply && apply->isEnabled());
    if (!path.isEmpty())
        EXPECT(dialog->grab().save(path + "/recall-options.png"));
    pause->setChecked(true);
    apply->click();
    until([&] { return options->isEnabled(); });
    EXPECT_EQ(Epoch::answer("recall:allowed"sv, page)->get_u64().value_or(0), 0u);
    EXPECT(pause->isChecked());
    options->click();
    filter->setCurrentIndex(filter->findData("page"));
    until([&] { return rows->count() == 1 && rows->item(0)->data(Recall::Kind) == "page"; });
    options->click();
    dialog->findChild<QPushButton*>("epochRecallLock")->click();
    until([&] { return options->isEnabled(); });
    options->click();
    settle(140);
    EXPECT_EQ(rows->count(), 0);
    filter->setCurrentIndex(filter->findData("tab"));
    until([&] { return rows->count() == 2; });
    VERIFY(!asleep.is_loaded());
    rows->setCurrentRow(rows->item(0)->text() == "The kelp forest" ? 0 : 1);
    auto* button = dialog->findChild<QPushButton*>("epochRecallOpen");
    VERIFY(button && button->isEnabled());
    button->click();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    until([&] { return host.current_tab() == &asleep && !host.view().is_loading() && host.view().title() == "The kelp forest"sv; });
    EXPECT_EQ(host.tab_count(), 2);

    dialog = open("/recall kelp"sv);
    field = dialog->findChild<QLineEdit*>("epochRecallQuery");
    rows = dialog->findChild<QListWidget*>("epochRecallResults");
    filter = dialog->findChild<QComboBox*>("epochRecallFilter");
    filter->setCurrentIndex(filter->findData("note"));
    field->setText("no such result");
    field->setText("harbour");
    until([&] { return rows->count() == 1 && rows->item(0)->data(Recall::Kind) == "note"; });
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(field, &enter);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    auto target = MUST(String::formatted("about:notes?id={}", note_id));
    until([&] { return host.view().url().serialize() == target; });
    EXPECT_EQ(host.tab_count(), 3);
    host.activate_tab(host.tab_index(original));
    dialog = open("/recall seaweed"sv);
    rows = dialog->findChild<QListWidget*>("epochRecallResults");
    until([&] { return rows->count() == 1 && rows->item(0)->data(Recall::Kind) == "reading"; });
    epoch_clear_trails();
    EXPECT(!dialog->isVisible());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    host.hide();
    delete &host;
    dbgln("Recall verified tab activation, local saved content, Keychain isolation, archive, pause, lock and clear-history dismissal");
}

}
