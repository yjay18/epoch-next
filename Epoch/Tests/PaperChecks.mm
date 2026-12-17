/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Looks.h>
#include <Epoch/Paper/Paper.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include "LocalPages.h"
#include "WindowChecks.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QShortcut>
#include <QTemporaryDir>
#include <QTimer>

#import <Cocoa/Cocoa.h>
#import <PDFKit/PDFKit.h>

namespace Ladybird {

static PDFDocument* read_pdf(QByteArray const& buffer, QString filename)
{
    VERIFY(buffer.startsWith("%PDF-") && buffer.size() > 900);
    auto* data = [NSData dataWithBytes:buffer.constData() length:buffer.size()];
    auto* doc = [[PDFDocument alloc] initWithData:data];
    VERIFY(doc && doc.pageCount);
    dbgln("Paper: {} has {} sheets and {} bytes", ak_string_from_qstring(filename), static_cast<size_t>(doc.pageCount), buffer.size());
    auto folder = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (!folder.isEmpty()) {
        auto* page = [doc pageAtIndex:0];
        auto* thumb = [page thumbnailOfSize:NSMakeSize(960, 1250) forBox:kPDFDisplayBoxMediaBox];
        auto* rep = [NSBitmapImageRep imageRepWithData:thumb.TIFFRepresentation];
        auto* png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@ {}];
        EXPECT([png writeToFile:(folder + "/" + filename + "-sheet.png").toNSString() atomically:YES]);
        EXPECT([data writeToFile:(folder + "/" + filename + ".pdf").toNSString() atomically:YES]);
    }
    return doc;
}

void check_paper(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    size_t requests = 0;
    LocalPages site([&](StringView path) {
        ++requests;
        if (path == "/secret"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Payment</title><article><p>Do not print</p><input type=password></article>)HTML");
        if (path == "/long"sv)
            return ByteString(R"HTML(<!doctype html><link rel=icon href=data:,><title>Long</title><article><p>Short copy</p></article><div style="height:100000px"></div>)HTML");
        StringBuilder html;
        html.append(R"HTML(<!doctype html><meta charset=utf-8><title>Tides</title><link rel=icon href=data:,>
        <style>
        body{padding:42px 12%;background:#fbf4df;color:#1b3444;font:16px/1.5 system-ui}
        h1{font:48px Georgia}header{background:#1b504f;color:white;padding:28px;font-size:20px}
        h2{color:#964522}blockquote{padding-left:12px;border-left:3px solid #bb6622}
        </style>
        <header>SHORELINE JOURNAL · FIELD NOTES</header>
        <nav>Do not index this navigation</nav>
        <article><h1>Between two tides</h1>
        <p>As the tide recedes, a different world takes shape in the hollows of the shoreline.</p>
        <blockquote>Our first visit was on a still morning in late May.</blockquote>
        <h2>At the edge of the Atlantic</h2>)HTML"sv);
        for (int i = 0; i < 42; ++i) {
            if (i == 16)
                html.append("<h2>Further down the shore</h2>"sv);
            html.appendff("<p>Marker{}end — The little pools in this corner of the bay are hidden for six hours at a time. Seaweeds drift back and forth along the edge of the rocks.</p>", i);
        }
        html.append("<p>Last paragraph before the tide returns.</p></article><div hidden>Hidden words</div>"sv);
        return html.to_byte_string();
    });
    auto& window = app.new_window({ site.url("/shore?omit=path-only"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.resize(1152, 824);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    app.set_active_window(window);
    auto dialog = [&] { return window.findChild<QDialog*>("epochPaperPreview"); };
    auto until = [&](auto condition) {
        QTimer wake;
        wake.start(35);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(8000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition()) {
            dbgln("Paper wait ended on {} loading={} visible={}", window.view().title(), window.view().is_loading(), window.view().isVisible());
            for (auto* message : window.findChildren<QLabel*>()) {
                if (message->isVisible() && !message->text().isEmpty())
                    dbgln("Paper label: {}", ak_string_from_qstring(message->text().left(160)));
            }
        }
        VERIFY(condition());
    };
    auto open = [&](StringView command) {
        app.set_active_window(window);
        if (command.is_empty()) {
            auto* shortcut = window.findChild<QShortcut*>("epochPrintShortcut");
            VERIFY(shortcut && shortcut->key() == QKeySequence::Print);
            EXPECT(QMetaObject::invokeMethod(shortcut, "activated", Qt::DirectConnection));
        } else {
            EXPECT(handle_epoch_command(window.view(), command));
        }
        until([&] { return dialog() && dialog()->isVisible(); });
        settle(120);
    };
    auto cancel = [&] {
        QPointer<QDialog> guard(dialog());
        guard->reject();
        settle(80);
        EXPECT(guard.isNull());
        app.set_active_window(window);
    };
    auto button = [&](char const* name) {
        auto* result = dialog()->findChild<QPushButton*>(name);
        VERIFY(result);
        return result;
    };
    auto box = [&](char const* name) {
        auto* result = dialog()->findChild<QComboBox*>(name);
        VERIFY(result);
        return result;
    };
    auto save_shot = [&](QString name) {
        settle(100);
        auto folder = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
        if (!folder.isEmpty())
            EXPECT(dialog()->grab().save(folder + "/" + name + ".png"));
    };
    auto check_control = [&](QWidget& control) {
        // A translucent control must be composited over the panel. Dropping
        // its alpha produces dark-on-dark in light mode, and the reverse.
        auto pixels = dialog()->grab().toImage();
        auto point = control.mapTo(dialog(), QPoint(6, control.height() / 2));
        auto fill = pixels.pixelColor(point * pixels.devicePixelRatio());
        auto ink = Theme::panel().text;
        EXPECT(qAbs(fill.lightness() - ink.lightness()) > 85);
    };
    auto navigate = [&](String url, StringView expected) {
        app.set_active_window(window);
        auto address = URL::Parser::basic_parse(url).value();
        window.view().load_from_user_input(address);
        until([&] { return window.view().title() == expected && !window.view().is_loading(); });
        settle(180);
    };
    until([&] { return window.view().title() == "Tides"sv && !window.view().is_loading(); });
    settle(220);
    dbgln("Paper: native print shortcut, pagination and original image");
    open({});
    VERIFY(button("epochPaperPrint")->isDefault() && button("epochPaperSave")->isEnabled());
    save_shot("article");
    check_control(*button("epochPaperSave"));
    check_control(*box("epochPaperContent"));
    EXPECT(button("epochPaperNext")->isEnabled());
    button("epochPaperNext")->click();
    VERIFY(button("epochPaperPrevious")->isEnabled());
    button("epochPaperPrevious")->click();
    button("epochPaperZoom")->click();
    save_shot("article-width");
    button("epochPaperZoom")->click();
    auto* doc = read_pdf(Paper::make_pdf(*dialog()), "article");
    auto text = QString::fromNSString(doc.string);
    EXPECT(doc.pageCount >= 2 && text.contains("Between two tides") && text.contains("Last paragraph"));
    EXPECT(!text.contains("omit=path-only") && !text.contains("Do not index") && !text.contains("Hidden words"));
    for (int i = 0; i < 42; ++i)
        EXPECT_EQ(text.count(QString("Marker%1end").arg(i)), 1);
    auto count = doc.pageCount;
    box("epochPaperText")->setCurrentIndex(2);
    auto* large = read_pdf(Paper::make_pdf(*dialog()), "large");
    EXPECT(large.pageCount > count);
    box("epochPaperSize")->setCurrentIndex(1);
    box("epochPaperOrientation")->setCurrentIndex(1);
    auto* landscape = read_pdf(Paper::make_pdf(*dialog()), "letter");
    auto bounds = [[landscape pageAtIndex:0] boundsForBox:kPDFDisplayBoxMediaBox];
    EXPECT(qAbs(bounds.size.width - 792) < 1 && qAbs(bounds.size.height - 612) < 1);
    box("epochPaperOrientation")->setCurrentIndex(0);
    box("epochPaperContent")->setCurrentIndex(1);
    until([&] { return button("epochPaperSave")->isEnabled(); });
    EXPECT(!box("epochPaperText")->isEnabled());
    save_shot("page-image");
    auto* appearance = read_pdf(Paper::make_pdf(*dialog()), "full-page");
    EXPECT(appearance.pageCount >= 2);
    EXPECT(!QString::fromNSString(appearance.string).contains("Marker11end"));
    EXPECT_EQ(requests, 1u);
    cancel();
    dbgln("Paper: save a file through the offscreen file dialog and reopen in PDFKit");
    open("/pdf"sv);
    EXPECT(button("epochPaperSave")->isDefault());
    button("epochPaperSave")->click();
    auto* picker = dialog()->findChild<QFileDialog*>("epochPaperFile");
    VERIFY(picker && picker->testOption(QFileDialog::DontUseNativeDialog));
    auto path = scratch.filePath("shore.pdf");
    picker->setDirectory(scratch.path());
    picker->selectFile(path);
    settle(200);
    EXPECT(QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection));
    until([&] { return !dialog() && QFile::exists(path); });
    QFile file(path);
    VERIFY(file.open(QIODevice::ReadOnly));
    auto* saved = read_pdf(file.readAll(), "saved");
    EXPECT_EQ(saved.pageCount, count);
    EXPECT(QString::fromNSString(saved.string).contains("Marker41end"));
    EXPECT_EQ(requests, 1u);

    auto look = Epoch::answer("looks:get"sv);
    auto options = MUST(JsonValue::from_string(R"({"id":"ink","mode":"dark","adjust":{"strength":0}})"sv));
    options.as_object().set("revision"sv, look->as_object().get_string("revision"sv).value());
    EXPECT(Epoch::answer("looks:apply"sv, move(options))->as_object().get_bool("ok"sv) == true);
    Epoch::refresh_look();
    settle(120);
    EXPECT(Theme::is_dark());
    open("/pdf"sv);
    save_shot("article-dark");
    check_control(*button("epochPaperPrint"));
    check_control(*box("epochPaperOrientation"));
    cancel();
    auto updated = Epoch::answer("looks:get"sv);
    JsonObject undo;
    undo.set("revision"sv, updated->as_object().get_string("revision"sv).value());
    EXPECT(Epoch::answer("looks:undo"sv, move(undo))->as_object().get_bool("ok"sv) == true);
    Epoch::refresh_look();
    settle(120);

    dbgln("Paper: navigation cancels a preview and oversized bitmaps keep the text option");
    open("/print"sv);
    navigate(site.url("/long"sv).serialize(), "Long"sv);
    until([&] { return !dialog(); });
    open("/pdf"sv);
    box("epochPaperContent")->setCurrentIndex(1);
    until([&] { return dialog()->findChild<QLabel*>("epochPaperStatus")->text().contains("unavailable"); });
    EXPECT(!button("epochPaperSave")->isEnabled());
    box("epochPaperContent")->setCurrentIndex(0);
    EXPECT(button("epochPaperSave")->isEnabled());
    cancel();
    auto refused_image = [&](WebContentView& view) {
        bool finished = false;
        view.take_epoch_document([&](auto bitmap) {
            EXPECT(!bitmap.has_value());
            finished = true;
        });
        until([&] { return finished; });
    };
    navigate(site.url("/secret"sv).serialize(), "Payment"sv);
    EXPECT(handle_epoch_command(window.view(), "/pdf"sv));
    until([&] {
        for (auto* message : window.findChildren<QLabel*>()) {
            if (message->isVisible() && message->text().contains("sensitive"))
                return true;
        }
        return false;
    });
    EXPECT(!dialog());
    refused_image(window.view());

    dbgln("Paper: Reader annotations, formatted Notes and a drawing via the active document");
    JsonObject fields;
    fields.set("url"sv, "https://tidal.test/book"_string);
    fields.set("title"sv, "Winter at sea"_string);
    fields.set("capture"sv, R"({"url":"https://tidal.test/book","blocks":[[1,"text","A cold day on the water."]]})"_string);
    auto item = Epoch::answer("reading:capture"sv, move(fields));
    auto article_id = item->as_object().get_string("id"sv).value();
    JsonObject mark;
    mark.set("id"sv, article_id);
    mark.set("quote"sv, "cold day"_string);
    mark.set("block"sv, 0);
    mark.set("start"sv, 2);
    VERIFY(Epoch::answer("reading:mark"sv, move(mark))->as_object().get_bool("ok"sv) == true);
    navigate(MUST(String::formatted("about:reading-list?id={}", article_id)), "Winter at sea"sv);
    open("/pdf"sv);
    auto* marks = dialog()->findChild<QCheckBox*>("epochPaperMarks");
    VERIFY(marks && marks->isChecked());
    auto* reader = read_pdf(Paper::make_pdf(*dialog()), "reader");
    auto body = QString::fromNSString(reader.string);
    EXPECT(body.contains("cold day") && body.contains("tidal.test") && !body.contains("/book"));
    save_shot("reader-print");
    marks->click();
    EXPECT(!marks->isChecked());
    EXPECT(Paper::make_pdf(*dialog()).startsWith("%PDF-"));
    cancel();
    auto note = Epoch::answer("docs:create"sv, MUST(JsonValue::from_string(R"JSON({"title":"Shore notes","markdown":"# Debrief\n- [x] Salt\n- [ ] Sample on the east side\n\n**Inspect** the low pools at noon.\n\n> A calm afternoon\n\n![Map](https://never.test/chart.png)"
})JSON"sv)));
    auto note_id = note->as_object().get_object("doc"sv)->get_string("id"sv).value();
    navigate(MUST(String::formatted("about:notes?id={}", note_id)), "Shore notes"sv);
    open({});
    auto* notes = read_pdf(Paper::make_pdf(*dialog()), "notes");
    auto note_text = QString::fromNSString(notes.string);
    EXPECT(note_text.contains("Debrief") && note_text.contains("Inspect") && note_text.contains("Salt"));
    EXPECT(!note_text.contains("**") && !note_text.contains("never.test"));
    save_shot("note-print");
    cancel();
    auto canvas = Epoch::answer("draw:get"sv, MUST(JsonValue::from_string(R"({"id":"ca11ab1e00000000"})"sv)));
    auto drawing = MUST(JsonValue::from_string(R"({"id":"ca11ab1e00000000","scene":{"v":2,"paper":"white","elements":[{"id":"aaaaaaaa","type":"rect","x":0,"y":0,"w":220,"h":110,"text":"First","size":18},{"id":"bbbbbbbb","type":"ellipse","x":360,"y":0,"w":220,"h":110}]}})"sv));
    drawing.as_object().set("expected"sv, canvas->as_object().get_object("drawing"sv)->get_u64("updatedAt"sv).value());
    VERIFY(Epoch::answer("draw:save"sv, move(drawing))->as_object().get_bool("ok"sv) == true);
    navigate("about:draw"_string, "Canvas"sv);
    open("/pdf"sv);
    auto* picture = read_pdf(Paper::make_pdf(*dialog()), "drawing");
    EXPECT_EQ(picture.pageCount, 1u);
    EXPECT(!dialog()->findChild<QComboBox*>("epochPaperText"));
    save_shot("drawing-print");
    cancel();

    dbgln("Paper: private tabs refuse both the shortcut and direct bitmap requests");
    auto& other = app.new_window({ site.url("/other"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    other.setAttribute(Qt::WA_DontShowOnScreen);
    other.show();
    app.set_active_window(other);
    until([&] { return !other.view().is_loading() && other.view().title() == "Tides"sv; });
    EXPECT(handle_epoch_command(other.view(), "/pdf"sv));
    open_epoch_paper(other.view(), true);
    refused_image(other.view());
    settle(220);
    EXPECT(!other.findChild<QDialog*>("epochPaperPreview"));
    EXPECT(!dialog());
    delete &other;
    delete &window;
    settle(120);
}

}
