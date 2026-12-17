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
#include <Epoch/Epoch.h>
#include <Epoch/Inspector/Read.h>
#include <LibWebView/ContextMenuRequest.h>
#include <QClipboard>
#include <QDialog>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <UI/Qt/Application.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

void check_text_lens(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        ++loads;
        auto html = ByteString(R"HTML(<!doctype html><meta charset=utf-8><title>Arrivals</title><link rel=icon href=data:,>
        <style>
          body { background:#f7f4ed; margin:0; color:#212934; font:16px system-ui }
          header { position:absolute; left:98px; top:64px; font:600 24px/34px EpochMissing, Georgia, serif; letter-spacing:1px }
          small { position:absolute; top:73px; left:515px; color:#406465; letter-spacing:2px }
          img { position:absolute; left:98px; top:134px; width:560px; height:248px; box-shadow:0 10px 24px #24373918 }
          footer { position:absolute; top:414px; left:98px; color:#54666a; font-size:15px; }
        </style>
        <header>Harbour bulletin</header><small>SPRING &nbsp; / &nbsp; 07</small>
        <img alt="Timetable"><footer>Unselected destinations are on the next page.</footer>
        <script>
          const canvas = document.createElement('canvas');
          canvas.width = 1120; canvas.height = 496;
          const ctx = canvas.getContext('2d');
          ctx.scale(2, 2);
          ctx.fillStyle = '#ffffff'; ctx.fillRect(0,0,560,248);
          ctx.fillStyle = '#1f5554'; ctx.fillRect(0,0,12,248);
          ctx.font = 'bold 36px Arial'; ctx.fillText('HARBOUR EXPRESS', 38, 67);
          ctx.fillStyle = '#26323a'; ctx.font = '30px Arial';
          ctx.fillText('Departure 18:25',38,138);
          ctx.fillText('West Pier',38,190);
          const image = document.querySelector('img');
          image.onload = () => document.title = 'Harbour bulletin';
          image.src = canvas.toDataURL('image/png');
          document.addEventListener('click', () => document.title = 'Unexpected click');
        </script>)HTML");
        if (path == "/restricted"sv)
            return ByteString::formatted("{}<input type=password>", html);
        return html;
    });
    auto page = site.url("/harbour"sv);
    auto open = [&](WebView::IsPrivate privacy) -> BrowserWindow& {
        auto& host = app.new_window({ page }, {}, BrowserWindow::IsPopupWindow::No, privacy, {}, ShowWindow::No);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(920, 680);
        host.show();
        host.activateWindow();
        app.set_active_window(host);
        until("timetable image"sv, [&] { return host.view().title() == "Harbour bulletin"sv && !host.view().is_loading(); });
        settle(190);
        return host;
    };
    auto& host = open(WebView::IsPrivate::No);
    auto& view = host.view();
    auto* clipboard = QApplication::clipboard();
    clipboard->setText("test baseline");
    auto docs = [] {
        auto reply = Epoch::answer("docs:list"sv, JsonObject {});
        VERIFY(reply.has_value() && reply->is_object());
        return reply->as_object().get_array("docs"sv).value();
    };
    EXPECT(docs().is_empty());
    auto type = [&] { return view.findChild<QFrame*>("epochTypeface"); };
    context_click(view, { 105, 80 }, "Identify font");
    until("fallback font card"sv, [&] { return type() && type()->isVisible(); });
    dbgln("Native fallback CSS {}", clipboard->text().toStdString().c_str());
    EXPECT_EQ(clipboard->text(), "font: 600 24px/34px Georgia;");
    capture(*type(), "font-card");
    auto* style = type()->findChild<QPushButton*>("copyTypeStyle");
    VERIFY(style);
    style->click();
    EXPECT(clipboard->text().contains("letter-spacing: 1px;"));
    EXPECT(clipboard->text().contains("color: #212934;"));
    settle(930);
    VERIFY(!type());
    clipboard->setText("test baseline");
    context_click(view, { 726, 75 }, "Identify font");
    settle(200);
    EXPECT(!type() && clipboard->text() == "test baseline");

    auto overlay = [&] { return view.findChild<QWidget*>("epochInspector"); };
    auto dialog = [&] { return view.findChild<QDialog*>("epochTextLens"); };
    auto select = [&](bool image) {
        if (image)
            context_click(view, { 324, 218 }, "Read text from image");
        else
            EXPECT(handle_epoch_command(view, "/ocr"sv));
        until("text lens overlay"sv, [&] { return overlay() && overlay()->isVisible(); });
        if (image) {
            dbgln("Image-only lens region {}", overlay()->accessibleDescription().toStdString().c_str());
            EXPECT(overlay()->accessibleDescription().contains("560"));
            EXPECT(overlay()->accessibleDescription().contains("248"));
        } else {
            auto mouse = [&](QEvent::Type type, QPointF point) {
                QMouseEvent event(type, point, point, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                    type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(overlay(), &event);
            };
            // Deliberately omit the third line of the image.
            mouse(QEvent::MouseButtonPress, { 116, 144 });
            mouse(QEvent::MouseMove, { 641, 289 });
            mouse(QEvent::MouseButtonRelease, { 641, 289 });
        }
        settle(50);
    };
    auto key = [](QWidget& target, Qt::Key code) {
        QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease, code, Qt::NoModifier);
        QApplication::sendEvent(&target, &down);
        QApplication::sendEvent(&target, &up);
    };
    auto read = [&]() -> QPlainTextEdit* {
        QElapsedTimer elapsed;
        elapsed.start();
        key(*overlay(), Qt::Key_Return);
        until("local Vision review"sv, [&] { return dialog() && dialog()->isVisible(); });
        auto* editor = dialog()->findChild<QPlainTextEdit*>("readText");
        VERIFY(editor);
        until("recognized timetable"sv, [&] { return !editor->isReadOnly() || !editor->placeholderText().contains("Reading the selection"); }, 24000);
        dbgln("Vision after {} ms: {} {}", elapsed.elapsed(), editor->placeholderText().toStdString().c_str(), editor->toPlainText().toStdString().c_str());
        settle(90);
        capture(*dialog(), "text-review");
        VERIFY(!editor->isReadOnly());
        EXPECT(editor->toPlainText().contains("HARBOUR EXPRESS", Qt::CaseInsensitive));
        EXPECT(editor->toPlainText().contains("18:25"));
        EXPECT(!editor->toPlainText().contains("Unselected"));
        EXPECT(docs().is_empty() && loads == 1 && view.title() == "Harbour bulletin"sv);
        return editor;
    };
    select(false);
    capture(*overlay(), "text-selection");
    auto* selected = read();
    EXPECT(!selected->toPlainText().contains("West Pier"));
    EXPECT(clipboard->text() == "test baseline");
    auto copy = selected->toPlainText();
    dialog()->findChild<QPushButton*>("copyLens")->click();
    settle(100);
    EXPECT(!dialog() && clipboard->text() == copy);
    select(true);
    capture(*overlay(), "text-image");
    auto* all = read();
    EXPECT(all->toPlainText().contains("West Pier", Qt::CaseInsensitive));
    auto* crop = dialog()->findChild<QWidget*>("textCrop");
    VERIFY(crop);
    auto width = qMin(crop->width() - 24., (crop->height() - 24.) * 560 / 248);
    click(*crop, { crop->width() * .5 - width * .23, crop->height() * .5 + width * (180 - 124) / 560 });
    EXPECT(all->textCursor().selectedText().contains("West Pier", Qt::CaseInsensitive));
    capture(*dialog(), "text-line");
    all->insertPlainText("Pier 7 · São Jorge");
    EXPECT(clipboard->text() == copy && docs().is_empty());
    dialog()->findChild<QPushButton*>("noteLens")->click();
    until("edited text in Notes"sv, [&] { return host.tab_count() == 2 && host.view().url().serialize().bytes_as_string_view().starts_with("about:notes?id="sv); });
    auto list = docs();
    VERIFY(list.size() == 1);
    auto saved = Epoch::answer("docs:get"sv, list.at(0));
    VERIFY(saved.has_value() && saved->is_object());
    auto note = saved->as_object().get_object("doc"sv);
    VERIFY(note.has_value());
    auto markdown = note->get_string("markdown"sv).value();
    EXPECT(markdown.contains("Pier 7 · São Jorge"sv));
    EXPECT(!markdown.contains("West Pier"sv) && !markdown.contains("/harbour"sv));
    host.activate_tab(0);
    settle(220);
    select(true);
    key(*overlay(), Qt::Key_Escape);
    settle(100);
    EXPECT(!dialog() && !overlay());
    select(false);
    key(*overlay(), Qt::Key_Return);
    until("pending review"sv, [&] { return dialog() && dialog()->isVisible(); });
    auto restricted = site.url("/restricted"sv);
    host.current_tab()->navigate(restricted);
    until("sensitive source"sv, [&] { return view.url() == restricted && !view.is_loading() && view.title() == "Harbour bulletin"sv; });
    settle(250);
    EXPECT(!dialog() && !overlay());
    EXPECT(handle_epoch_command(view, "/text lens"sv));
    context_click(view, { 105, 80 }, "Identify font");
    settle(220);
    EXPECT(!dialog() && !overlay() && !type() && clipboard->text() == copy);
    auto& guest = open(WebView::IsPrivate::Yes);
    {
        QMenu menu(&guest.view());
        TextLens::add_menu(menu, WebView::ContextMenuRequest {});
        EXPECT(menu.isEmpty());
    }
    (void)handle_epoch_command(guest.view(), "/ocr"sv);
    settle(200);
    EXPECT(!guest.view().findChild<QWidget*>("epochInspector"));
    EXPECT(docs().size() == 1 && loads == 3 && clipboard->text() == copy);
    dbgln("Font fallback, region and image OCR, box selection, editing, copy, saving, cancel, navigation and private restrictions passed");
    delete &guest;
    delete &host;
    settle(100);
}

}
