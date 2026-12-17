/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "WindowChecks.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CommandSuggestions.h>
#include <LibCore/EventLoop.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include "WindowShot.h"
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QTimer>

namespace Ladybird {

void check_files(Application& app)
{
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    auto source = scratch.filePath("Ferry.csv");
    auto output = scratch.filePath("Chosen.csv");
    QByteArray bytes("Station,Trips,Hours\n");
    for (int i = 0; i < 50000; ++i) {
        bytes += "Pier " + QByteArray::number(i % 3) + ',' + QByteArray::number((i % 3 + 1) * 2) + ',' + QByteArray::number(i % 24) + '\n';
    }
    {
        QFile file(source);
        VERIFY(file.open(QIODevice::WriteOnly | QIODevice::NewOnly));
        VERIFY(file.write(bytes) == bytes.size());
    }
    auto& loop = Core::EventLoop::current();
    auto settle = [&](int ms) {
        bool done = false;
        QTimer::singleShot(ms, [&] { done = true; });
        loop.spin_until([&] { return done; });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    auto until = [&](StringView stage, auto condition) {
        QTimer wake;
        wake.start(20);
        QTimer limit;
        limit.setSingleShot(true);
        limit.start(8000);
        loop.spin_until([&] { return condition() || !limit.isActive(); });
        if (!condition())
            warnln("Files: timed out waiting for {}", stage);
        VERIFY(condition());
    };
    auto& host = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 900);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    settle(220);
    auto click = [&](double x, double y) {
        auto& view = host.view();
        QPointF at(x, y);
        QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &up);
        settle(180);
    };
    auto* original = host.current_tab();
    auto text = "/lab sum Trips by Station"_string;
    auto choices = Epoch::command_suggestions(text, 8, WebView::IsPrivate::No);
    VERIFY(choices.has_value() && choices->size() == 1 && choices->first().text == text);
    EXPECT(Epoch::command_suggestions(text, 8, WebView::IsPrivate::Yes)->is_empty());
    EXPECT(handle_epoch_command(host.view(), text));
    EXPECT_NE(host.current_tab(), original);
    auto* files = host.current_tab();
    auto& view = host.view();
    until("fresh workspace"sv, [&] { return view.title() == "Data Lab · Files"sv && !view.is_loading(); });
    settle(400);
    EXPECT_EQ(view.url().serialize(), "about:files"sv);
    save_test_window(host, "files-native-start");
    auto picker = [&] { return host.findChild<QFileDialog*>("epochFilesPicker"); };
    auto select = [&](QString const& path, QFileDialog::AcceptMode mode) {
        until("file picker"sv, [&] { return picker() && picker()->isVisible(); });
        VERIFY(picker()->testOption(QFileDialog::DontUseNativeDialog));
        EXPECT(picker()->acceptMode() == mode);
        if (mode == QFileDialog::AcceptSave) {
            EXPECT_EQ(picker()->defaultSuffix(), "csv");
            EXPECT(QFileInfo(picker()->selectedFiles().first()).fileName() == "Ferry.csv");
        }
        picker()->setDirectory(scratch.path());
        auto* entry = picker()->findChild<QLineEdit*>("fileNameEdit");
        VERIFY(entry);
        entry->setFocus();
        entry->selectAll();
        entry->insert(QFileInfo(path).fileName());
        until("picked path"sv, [&] { return picker()->selectedFiles() == QStringList { path }; });
        settle(120);
        dbgln("Files: confirmed the selected path in the temporary directory");
        EXPECT(QMetaObject::invokeMethod(picker(), "accept", Qt::DirectConnection));
    };
    click(view.width() * .15, 96);
    until("cancel picker"sv, [&] { return picker() && picker()->isVisible(); });
    picker()->reject();
    settle(150);
    EXPECT(!picker() && view.title() == "Data Lab · Files"sv);
    click(view.width() * .15, 96);
    select(source, QFileDialog::AcceptOpen);
    QElapsedTimer clock;
    clock.start();
    {
        QTimer wake;
        wake.start(20);
        loop.spin_until([&] { return view.title() == "Ferry.csv · Files"sv || clock.elapsed() > 2000; });
        if (view.title() != "Ferry.csv · Files"sv) {
            dbgln("Files: current title {}, picker still visible {}", view.title(), picker() && picker()->isVisible());
            save_test_window(host, "files-accept");
        }
    }
    until("50k rows"sv, [&] { return view.title() == "Ferry.csv · Files"sv; });
    EXPECT(!view.url().serialize().contains("Trips"sv));
    EXPECT(!view.url().serialize().contains("Ferry"sv));
    // Wait for the actual series color on the compositor, not only the title
    // or a DOM mutation. The split between chrome and WebContent stays intact.
    bool ready = false;
    int frames = 0;
    while (!ready && clock.elapsed() < 7000) {
        bool seen = false;
        view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
            auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
            int samples = 0;
            if (bitmap) {
                for (int y = bitmap->height() / 4; y < bitmap->height() * 2 / 3; y += 3) {
                    for (int x = bitmap->width() / 2; x < bitmap->width() * 9 / 10; x += 3) {
                        auto color = bitmap->get_pixel(x, y);
                        if (color.green() > color.red() + 40 && color.green() > color.blue() + 8)
                            ++samples;
                    }
                }
            }
            ready = samples > 350;
            seen = true;
        });
        loop.spin_until([&] { return seen; });
        ++frames;
        if (!ready)
            settle(12);
    }
    auto elapsed = clock.elapsed();
    dbgln("Files: 50,000 rows, {} bytes, {} ms from picker accept return to rendered bars ({} snapshot probes)", bytes.size(), elapsed, frames);
    save_test_window(host, "files-native-table");
    VERIFY(ready);
    EXPECT(handle_epoch_command(view, "/files"sv));
    EXPECT_EQ(host.current_tab(), files);
    EXPECT_EQ(host.tab_count(), 2);
    click(view.width() - 112., 39);
    select(output, QFileDialog::AcceptSave);
    until("exported copy"sv, [&] { return QFile::exists(output); });
    for (auto const& path : { source, output }) {
        QFile file(path);
        VERIFY(file.open(QIODevice::ReadOnly));
        EXPECT(file.readAll() == bytes);
    }
    settle(160);
    click(view.width() * .21 + 144., 399);
    settle(220);
    save_test_window(host, "files-native-pin");
    QKeyEvent down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
    QKeyEvent up(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier, "\r");
    QApplication::sendEvent(&view, &down);
    QApplication::sendEvent(&view, &up);
    until("pinned dashboard"sv, [&] {
        auto result = Epoch::answer("dashboard:get"sv, JsonObject {});
        auto const& widgets = *result->as_object().get_object("board"sv)->get_array("widgets"sv);
        return widgets.at(0).as_string() == "insights"sv;
    });
    settle(260);
    EXPECT(handle_epoch_command(view, "/work"sv));
    until("visible dashboard"sv, [&] { return host.view().title() == "Work · Dashboard"sv && !host.view().is_loading(); });
    settle(650);
    save_test_window(host, "files-native-dashboard");
    auto& guest = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    EXPECT(handle_epoch_command(guest.view(), text));
    EXPECT(handle_epoch_command(guest.view(), "/files"sv));
    settle(120);
    EXPECT_EQ(guest.tab_count(), 1);
    EXPECT(!guest.findChild<QFileDialog*>());
    EXPECT_EQ(guest.view().url().serialize(), "about:blank"sv);
    dbgln("Files: cancelled, selected, rendered, exported byte-for-byte, pinned and refused in private");
}

}
