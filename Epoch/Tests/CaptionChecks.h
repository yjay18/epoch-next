/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "LocalPages.h"
#include "WindowWait.h"
#include <Epoch/Player.h>
#include <QAbstractButton>
#include <QComboBox>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>

namespace Ladybird {

static void check_captions(Application& app, BrowserWindow& host, LocalPages& site, int const& pages)
{
    using namespace WindowTest;
    auto& first = *host.current_tab();
    auto& source = first.view();
    auto panel = [&] { return host.findChild<QDialog*>("epochCaptions"); };
    auto button = [&](QString const& name) {
        auto* b = panel()->findChild<QAbstractButton*>(name);
        VERIFY(b && b->isVisible());
        return b;
    };
    auto visible = [&](QString const& text) {
        auto* line = panel() ? panel()->findChild<QLabel*>("ccText") : nullptr;
        return line && line->text().contains(text);
    };
    auto choose = [&](int index) {
        auto* box = panel()->findChild<QComboBox*>("ccTrack");
        VERIFY(box && index < box->count());
        box->setCurrentIndex(index);
        VERIFY(QMetaObject::invokeMethod(box, "activated", Qt::DirectConnection, Q_ARG(int, index)));
    };
    VERIFY(handle_epoch_command(source, "/captions"sv));
    until("start native captions"sv, [&] { return panel() && panel()->isVisible(); });
    QPointer<QDialog> window = panel();
    auto* tracks = window->findChild<QComboBox*>("ccTrack");
    VERIFY(tracks && tracks->count() == 3);
    EXPECT(tracks->currentText().startsWith("English"));
    EXPECT(tracks->itemText(1).contains("Gaeilge"));
    EXPECT(tracks->itemText(2).contains("file"));
    until("an English cue"sv, [&] { return visible("Morning") || visible("tide"); });
    until("caption at the boundary, with tags removed"sv, [&] { return visible("The tide is turning & the harbour is still."); });
    settle(90);
    capture(*window, "captions-live");
    EXPECT(handle_epoch_command(source, "/subtitles"sv));
    EXPECT(window == panel() && host.findChildren<QDialog*>("epochCaptions").size() == 1);
    auto* status = panel()->findChild<QLabel*>("ccStatus");
    VERIFY(status);
    window->showMinimized();
    settle(100);
    auto old = status->text();
    click(source, { 210, 70 });
    until("paused at overlapping cues"sv, [&] { return source.title() == "Sought A"sv; });
    settle(1000);
    EXPECT_EQ(status->text(), old);
    EXPECT(visible("tide"));
    window->showNormal();
    until("resume directly at the selected time"sv, [&] { return visible("old pier") && visible("Gulls"); });
    EXPECT(status->text().contains("0:14"));
    button("ccRecent")->click();
    auto* rows = window->findChild<QListWidget*>("ccLines");
    auto* search = window->findChild<QLineEdit*>("ccSearch");
    VERIFY(search && rows && rows->isVisible());
    EXPECT(rows->count() >= 2);
    EXPECT(!rows->item(0)->text().contains("Private metadata"));
    search->setText("TIDE");
    EXPECT_EQ(rows->count(), 1);
    EXPECT(!button("ccSave")->isEnabled());
    bool activated = false;
    auto activation = QObject::connect(rows, &QListWidget::itemActivated, rows, [&](QListWidgetItem*) { activated = true; });
    auto jump = [&] {
        activated = false;
        rows->setCurrentRow(0);
        rows->setFocus();
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(rows, &key);
        VERIFY(activated);
    };
    jump();
    until("seek to a filtered line and keep the player paused"sv, [&] { return visible("tide") && status->text().startsWith("Paused  0:01"); });
    search->clear();
    jump();
    until("seek to overlapping captions"sv, [&] { return visible("Gulls") && visible("old pier") && status->text().contains("0:12"); });
    QObject::disconnect(activation);
    settle(130);
    capture(*window, "captions-recent");
    button("ccSave")->click();
    until("save displayed lines only"sv, [&] { return host.view().url().serialize().bytes_as_string_view().starts_with("about:notes?id="sv); });
    auto docs = Epoch::answer("docs:list"sv, JsonObject {});
    VERIFY(docs.has_value() && docs->is_object());
    auto list = docs->as_object().get_array("docs"sv);
    VERIFY(list.has_value() && list->size() == 1);
    auto doc = Epoch::answer("docs:get"sv, list->at(0));
    VERIFY(doc.has_value() && doc->is_object());
    auto saved = doc->as_object().get_object("doc"sv);
    VERIFY(saved.has_value());
    auto text = saved->get_string("markdown"sv);
    VERIFY(text.has_value() && text->contains("old pier"sv) && text->contains("tide"sv));
    EXPECT(!text->contains("metadata"sv) && !text->contains("Inactive"sv) && !text->contains("fharraige"sv));
    button("ccVisit")->click();
    EXPECT(host.current_tab() == &first);
    button("ccRecent")->click();
    choose(1);
    until("change tracks while paused"sv, [&] { return visible("Tá an fharraige ciúin."); });
    button("ccLarger")->click();
    button("ccLater")->click();
    EXPECT_EQ(button("ccOffset")->text(), QString("+0.25 s"));
    until("adjusted subtitles"sv, [&] { return visible("fharraige"); });
    window->resize(440, 205);
    settle(90);
    auto check_header = [&] {
        VERIFY(status->width() >= status->fontMetrics().horizontalAdvance(status->text()));
        VERIFY(tracks->width() > tracks->fontMetrics().horizontalAdvance(tracks->currentText()) + 44);
    };
    check_header();
    capture(*window, "captions-irish");
    button("ccOffset")->click();
    click(source, { 810, 60 });
    until("no change to any original mode"sv, [&] { return source.title() == "Site modes unchanged"sv; });
    auto picker = [&] { return window->findChild<QFileDialog*>("ccPicker"); };
    choose(2);
    until("local picker"sv, [&] { return picker() && picker()->isVisible(); });
    picker()->reject();
    settle(90);
    EXPECT(!picker() && tracks->currentIndex() == 1 && visible("fharraige"));
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    QFile file(scratch.filePath("harbour.srt"));
    VERIFY(file.open(QIODevice::WriteOnly));
    VERIFY(file.write("1\n00:00:02,970 --> 00:00:06,000\nHere comes the ferry.\n\n2\n00:00:12,000 --> 00:00:18,000\nThe lantern <i>glows</i>.") > 0);
    file.close();
    choose(2);
    until("local destination"sv, [&] { return picker() && picker()->isVisible(); });
    picker()->setDirectory(scratch.path());
    auto* entry = picker()->findChild<QLineEdit*>("fileNameEdit");
    VERIFY(entry);
    entry->setFocus();
    entry->selectAll();
    entry->insert("harbour.srt");
    until("real fixture file selected"sv, [&] { return picker()->selectedFiles() == QStringList { file.fileName() }; });
    settle(120);
    VERIFY(QMetaObject::invokeMethod(picker(), "accept", Qt::DirectConnection));
    until("local subtitles synced to a paused tab"sv, [&] { return visible("The lantern glows."); });
    EXPECT(tracks->currentText().contains("Local"));
    click(source, { 410, 65 });
    until("seek backward"sv, [&] { return visible("Here comes the ferry."); });
    button("ccLater")->click();
    until("wait for a delayed subtitle"sv, [&] { return visible("Waiting"); });
    button("ccOffset")->click();
    until("reset the timing"sv, [&] { return visible("Here comes"); });
    settle(120);
    check_header();
    capture(*window, "captions-local");
    choose(0);
    until("back to site"sv, [&] { return visible("tide"); });
    click(source, { 620, 60 });
    until("losing the selected track closes the panel"sv, [&] { return !window; });
    VERIFY(handle_epoch_command(source, "/captions"sv));
    until("no previous track data in a new panel"sv, [&] { return visible("fharraige"); });
    window = panel();
    button("ccRecent")->click();
    EXPECT_EQ(window->findChild<QListWidget*>("ccLines")->count(), 1);
    click(source, { 980, 70 });
    until("a changed media source under an unchanged page"sv, [&] { return !window; });
    EXPECT_EQ(pages, 1);
    auto& guest = app.new_window({ site.url("/empty"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    guest.setAttribute(Qt::WA_DontShowOnScreen);
    guest.show();
    EXPECT(handle_epoch_command(guest.view(), "/captions"sv));
    EXPECT(!guest.findChild<QDialog*>("epochCaptions"));
    delete &guest;
    dbgln("Native captions checked: site subtitles in 2 languages, 2 excluded tracks, recent lines to Notes, 2 site seeks and 2 search jumps, local SRT, timing, inactive and replaced sources, {} media page GET.", pages);
}

}
