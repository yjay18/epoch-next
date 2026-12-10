/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <UI/Qt/Icon.h>

#include <QColor>
#include <QIcon>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QRectF>

namespace Dot {

// Draws a Dot 7x7 LED-grid icon for every chrome icon Dot defines; returns a null QPixmap to fall back to Ladybird's vector path.
QPixmap try_create_chrome_icon_pixmap(Ladybird::ChromeIcon, QColor, qreal device_pixel_ratio, int logical_size);

// Dotted site-settings dials (g-dials) with sliding knob dots when the popover opens.
QIcon create_site_settings_icon(QPalette const&, qreal knob_travel);

// Dot's dotted sun-over-horizon logomark in place of Ladybird's Lissajous figure.
void paint_logomark(QPainter&, QRectF const&, QColor const&);

}
