/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/Math.h>
#include <AK/StdLibExtras.h>
#include <Dot/FrameIcons.h>

#include <QPainter>
#include <QPointF>

namespace Dot {

void paint_logomark(QPainter& painter, QRectF const& rect, QColor const& color)
{
    // Dot's dotted-sphere mark on a 7x7 LED matrix, centered in rect (matches the Dot mark in Electron Dot).
    static constexpr int GRID = 7;
    auto side = min(rect.width(), rect.height());
    auto cell = side / GRID;
    auto origin = QPointF(rect.center().x() - (side / 2.0), rect.center().y() - (side / 2.0));

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);

    for (int row = 0; row < GRID; ++row) {
        for (int col = 0; col < GRID; ++col) {
            auto dx = (col - 3.0) / 3.0;
            auto dy = (row - 3.0) / 3.0;
            auto dist = hypot(dx, dy);
            if (dist > 1.05)
                continue;
            // Inner dots are larger and full brightness; outer ring tapers gently like Dot's LED sphere.
            auto weight = clamp(1.12 - (dist * 0.55), 0.35, 1.0);
            auto dot_color = color;
            dot_color.setAlphaF(color.alphaF() * clamp(0.45 + (weight * 0.55), 0.0, 1.0));
            painter.setBrush(dot_color);
            auto radius = cell * (0.24 + (0.16 * weight));
            painter.drawEllipse(QPointF(origin.x() + ((col + 0.5) * cell), origin.y() + ((row + 0.5) * cell)), radius, radius);
        }
    }
    painter.restore();
}

}
