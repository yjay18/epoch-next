/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <QColor>
#include <QPainter>
#include <QRectF>

namespace Dot {

// Dot's dotted-sphere logomark in place of Ladybird's Lissajous figure.
void paint_logomark(QPainter&, QRectF const&, QColor const&);

}
