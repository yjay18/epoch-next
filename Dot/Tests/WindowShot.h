/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <LibGfx/ShareableBitmap.h>
#include <QPainter>

namespace Ladybird {

// A QWidget grab misses the compositor layer on macOS. Pair it with a
// snapshot of the same view at the same size, with no screen capture.
inline void save_test_window(BrowserWindow& window, QString const& name)
{
    auto path = qEnvironmentVariable("DOT_SCREENSHOT_DIR");
    if (path.isEmpty())
        return;
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    auto& view = window.view();
    auto result = window.grab();
    bool done = false;
    view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
        done = true;
        auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
        EXPECT(bitmap);
        if (!bitmap)
            return;
        QImage image(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_RGB32);
        QPainter painter(&result);
        painter.drawImage(QRect(view.mapTo(&window, QPoint()), view.size()), image);
    });
    Core::EventLoop::current().spin_until([&] { return done; });
    EXPECT(result.save(path + "/" + name + ".png"));
}

}
