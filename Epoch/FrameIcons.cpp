/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StdLibExtras.h>
#include <Epoch/FrameIcons.h>

#include <QPainterPath>

namespace Epoch {

void paint_logomark(QPainter& painter, QRectF const& rect)
{
    auto scale = min(rect.width(), rect.height()) / 124;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(rect.center());
    painter.scale(scale, scale);
    painter.translate(-64, -64);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xec, 0xeb, 0xe6));
    painter.drawRoundedRect(QRectF(2, 2, 124, 124), 28, 28);

    QPainterPath aperture;
    aperture.arcMoveTo(QRectF(32, 32, 64, 64), 43);
    aperture.arcTo(QRectF(32, 32, 64, 64), 43, 274);
    aperture.moveTo(33, 64);
    aperture.lineTo(72.5, 64);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(9, 9, 10), 11, Qt::SolidLine, Qt::RoundCap));
    painter.drawPath(aperture);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xff, 0x6a, 0x2b));
    painter.drawEllipse(QPointF(96, 64), 6.5, 6.5);
    painter.restore();
}

}
