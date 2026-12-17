/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QPainter>
#include <QPainterPath>
#include <QWidget>

namespace Ladybird::Ghost {

inline void paint_companion(QPainter& painter, QRectF const& area, QColor fill, QColor eyes)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(area.topLeft());
    painter.scale(area.width() / 24, area.height() / 24);
    QPainterPath outline;
    outline.moveTo(3, 19.8);
    outline.lineTo(3, 11);
    outline.cubicTo(3, -1.6, 21, -1.6, 21, 11);
    outline.lineTo(21, 19.8);
    outline.cubicTo(21, 24.7, 16.9, 17.2, 14.5, 20.5);
    outline.cubicTo(12.8, 22.8, 11.2, 22.8, 9.5, 20.5);
    outline.cubicTo(7.1, 17.2, 3, 24.7, 3, 19.8);
    painter.fillPath(outline, fill);
    painter.setBrush(eyes);
    painter.setPen(Qt::NoPen);
    for (auto x : { 9.4, 15.6 })
        painter.drawEllipse(QPointF(x, 11.3), 1.38, 2.22);
    painter.restore();
}

// A still illustration while no page has been approved. The guest renderer
// doesn't exist yet. Painting is tied to Qt exposure, with no animation loop.
class Crossing final : public QWidget {
public:
    explicit Crossing(QWidget& parent)
        : QWidget(&parent)
    {
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAccessibleName("A sailboat crossing a quiet inlet");
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient sky(0, 0, 0, height() * .60);
        sky.setColorAt(0, QColor(153, 170, 197));
        sky.setColorAt(.46, QColor(241, 193, 176));
        sky.setColorAt(.85, QColor(255, 215, 164));
        sky.setColorAt(1, QColor(255, 234, 187));
        p.fillRect(rect(), sky);
        auto scale = qMin(width() / 650., height() / 635.);
        p.translate(width() * .5, height() * .56);
        p.scale(scale, scale);
        p.setPen(Qt::NoPen);
        QRadialGradient glow(34, -106, 202);
        glow.setColorAt(0, QColor(255, 241, 167, 229));
        glow.setColorAt(1, QColor(255, 194, 130, 0));
        p.setBrush(glow);
        p.drawEllipse(QPointF(34, -106), 202, 202);
        p.setBrush(QColor(255, 249, 213));
        p.drawEllipse(QPointF(34, -106), 59, 59);
        auto cloud = [&](double x, double y, double span) {
            p.setBrush(QColor(255, 241, 213, 90));
            p.drawEllipse(QPointF(x, y), span, 2.5);
            p.drawEllipse(QPointF(x + span * .22, y - 4.5), span * .47, 3.6);
            p.drawEllipse(QPointF(x - span * .65, y + 6), span * .66, 1.8);
        };
        cloud(-234, -184, 114);
        cloud(204, -144, 82);
        cloud(310, -159, 58);

        auto ridge = [&](QColor color, QPolygonF points) {
            p.setBrush(color);
            p.drawPolygon(points);
        };
        // Layered headlands keep the horizon in the middle as the desk resizes.
        ridge(QColor(194, 143, 143), {
            {-1400, -117}, {-242, -96}, {-149, -69}, {-77, -92}, {-53, -78}, {-28, -74}, {42, -46}, {86, -63}, {130, -45}, {210, -114}, {1400, -100}, {1400, 12}, {-1400, 12} });
        ridge(QColor(148, 112, 132), {
            {-1400, -110}, {-320, -104}, {-178, -125}, {-142, -114}, {-100, -79}, {-75, -74}, {-43, -53}, {26, -24}, {62, -18}, {137, -36}, {182, -79}, {222, -91}, {320, -139}, {1400, -108}, {1400, 12}, {-1400, 12} });
        ridge(QColor(92, 83, 115), {
            {-1400, -166}, {-331, -148}, {-276, -137}, {-241, -100}, {-209, -90}, {-191, -92}, {-145, -68}, {-124, -45}, {-88, -37}, {-39, -7}, {68, -3}, {156, -32}, {213, -67}, {236, -73}, {314, -123}, {1400, -126}, {1400, 12}, {-1400, 12} });
        QLinearGradient water(0, 0, 0, 259);
        water.setColorAt(0, QColor(252, 205, 164));
        water.setColorAt(.27, QColor(202, 148, 152));
        water.setColorAt(.75, QColor(94, 89, 128));
        water.setColorAt(1, QColor(56, 61, 93));
        p.fillRect(QRectF(-1400, 0, 2800, 1400), water);
        unsigned seed = 1138;
        auto sample = [&] {
            seed = seed * 1664525u + 1013904223u;
            return (seed >> 8) / 16777216.;
        };
        for (int i = 0; i < 192; ++i) {
            auto y = sample() * 248;
            auto glint = i < 72;
            auto x = glint ? 34 + (sample() - .5) * (108 - y * .21) : (sample() - .5) * 780;
            p.setBrush(glint ? QColor(255, 247, 185, qMax(0, 207 - int(y * .98))) : QColor(255, 241, 229, 70));
            p.drawEllipse(QPointF(x, y), (4 + 39 * sample()) * (glint ? .78 : 1), .4 + sample() * 1.3);
        }
        auto cape = [&](int side, int dy, QColor color) {
            p.save();
            p.translate(0, dy);
            p.scale(side, 1);
            ridge(color, { { -1400, -55 }, { -321, -71 }, { -223, -34 }, { -162, -14 }, { -103, -10 }, { -57, 0 }, { -190, 6 }, { -1400, 7 } });
            for (int i = 0; i < 260; ++i) {
                auto x = -355 + sample() * 242;
                auto base = -9 + .0013 * (x + 112) * (x + 112) * -1;
                auto h = (4 + sample() * 42) * (-x - 90) / 258;
                p.drawConvexPolygon(QPolygonF { { x, base - h }, { x + h * .14, base + 8 }, { x - h * .12, base + 8 } });
            }
            p.restore();
        };
        cape(1, 24, QColor(55, 60, 90));
        cape(-1, 45, QColor(42, 51, 79));

        p.save();
        p.translate(0, 143);
        p.setPen(QPen(QColor(49, 42, 65), 2.4));
        p.drawLine(1, -94, 1, 1);
        p.setPen(Qt::NoPen);
        ridge(QColor(255, 247, 213), { { -2, -88 }, { -2, -11 }, { -52, -11 } });
        ridge(QColor(244, 139, 90), { { 5, -81 }, { 43, -11 }, { 5, -11 } });
        ridge(QColor(244, 100, 58), { { 2, -98 }, { 26, -93 }, { 2, -88 } });
        ridge(QColor(34, 36, 62), { { -60, -5 }, { 54, -5 }, { 40, 8 }, { -38, 8 } });
        p.setBrush(QColor(255, 220, 187, 176));
        p.drawEllipse(QPointF(-20, 8), 85, 1.3);
        for (int i = 0; i < 18; ++i) {
            p.setBrush(i % 2 ? QColor(244, 130, 84, 113) : QColor(255, 231, 173, 109));
            p.drawEllipse(QPointF((sample() - .5) * 62, 16 + i * 3.5), 6 + sample() * 12, 1);
        }
        p.restore();

        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(62, 59, 84), 2.2, Qt::SolidLine, Qt::RoundCap));
        for (auto point : { QPointF(-105, -163), QPointF(-77, -181), QPointF(-67, -154) }) {
            QPainterPath bird;
            bird.moveTo(point + QPointF(-11, -4));
            bird.quadTo(point + QPointF(-4, -4), point);
            bird.quadTo(point + QPointF(2, -6), point + QPointF(9, -8));
            p.drawPath(bird);
        }
        p.setPen(Qt::NoPen);
        ridge(QColor(30, 39, 67), { { -1400, 131 }, { -340, 143 }, { -267, 164 }, { -224, 161 }, { -178, 191 }, { -136, 226 }, { -82, 244 }, { 11, 280 }, { 38, 1400 }, { -1400, 1400 } });
        ridge(QColor(28, 35, 58), { { 1400, 126 }, { 392, 135 }, { 310, 170 }, { 265, 172 }, { 221, 193 }, { 150, 195 }, { 90, 234 }, { -120, 310 }, { -1400, 505 }, { -1400, 1400 }, { 1400, 1400 } });
    }
};

}
