/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/EventLoop.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/ShareableBitmap.h>
#include <LibTest/TestCase.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/WebContentView.h>
#include <QApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QPainter>
#include <QTimer>

namespace Ladybird {

// A QWidget grab misses the compositor layer on macOS. Pair it with a
// snapshot of the same view at the same size, with no screen capture.
inline void save_test_surface(QWidget& window, QString const& name, WebContentView* pane, WebContentView* other_pane = nullptr, WebContentView* third_pane = nullptr)
{
    auto path = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (path.isEmpty())
        return;
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto result = window.grab();
    auto add_pane = [&](WebContentView& view) {
        // The first title and load finish may reach Qt before the compositor
        // presents a surface. Never save a blank QWidget as a successful shot.
        QElapsedTimer elapsed;
        elapsed.start();
        bool captured = false;
        do {
            bool done = false;
            view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
                auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
                if (!bitmap || qAbs(bitmap->width() - view.width() * view.device_pixel_ratio()) > 2
                    || qAbs(bitmap->height() - view.height() * view.device_pixel_ratio()) > 2) {
                    QTimer::singleShot(50, [&] { done = true; });
                    return;
                }
                QImage image(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_RGB32);
                QPainter painter(&result);
                painter.drawImage(QRect(view.mapTo(&window, QPoint()), view.size()), image);
                captured = done = true;
            });
            Core::EventLoop::current().spin_until([&] { return done; });
        } while (!captured && elapsed.elapsed() < 3500);
        EXPECT(captured);
    };
    if (pane)
        add_pane(*pane);
    if (other_pane)
        add_pane(*other_pane);
    if (third_pane)
        add_pane(*third_pane);
    for (auto overlay_name : { "epochAgentBanner", "epochDictationIndicator", "epochPasswordPrompt" }) {
        for (auto* overlay : window.findChildren<QWidget*>(QString::fromLatin1(overlay_name))) {
            if (!overlay->isVisible())
                continue;
            QPainter painter(&result);
            painter.drawPixmap(overlay->mapTo(&window, QPoint()), overlay->grab());
        }
    }
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (!widget->isVisible())
            continue;
        bool owned_by_window = widget->parentWidget() != nullptr && widget->parentWidget()->window() == &window;
        if (!owned_by_window)
            continue;
        auto* card = widget->findChild<QWidget*>(QStringLiteral("LadybirdSiteSettingsPopover"));
        bool is_login_menu = widget->objectName() == QStringLiteral("epochLoginMenu");
        if (!card && !is_login_menu)
            continue;
        QPainter painter(&result);
        painter.drawPixmap(widget->mapToGlobal(QPoint()) - window.mapToGlobal(QPoint()), widget->grab());
    }
    EXPECT(result.save(path + "/" + name + ".png"));
}

inline void save_test_window(BrowserWindow& window, QString const& name, WebContentView* other_pane = nullptr, WebContentView* third_pane = nullptr)
{
    save_test_surface(window, name, &window.view(), other_pane, third_pane);
}

}
