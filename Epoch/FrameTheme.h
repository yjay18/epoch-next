/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/Theme.h>

#include <QColor>
#include <QFont>
#include <QPalette>
#include <QRectF>
#include <QSize>
#include <QString>

class QLineEdit;
class QPainter;
class QPainterPath;

namespace Epoch {

// Compact bar geometry from Epoch Browser's shell.css (:root.compact + .term + .tab + .icon).
namespace FrameMetrics {
constexpr inline int TAB_STRIP_HEIGHT = 34;
constexpr inline int TOOLBAR_HEIGHT = 38;
constexpr inline int LOCATION_EDIT_HEIGHT = 30;
constexpr inline int LOCATION_EDIT_CORNER_RADIUS = 10;
constexpr inline int CONTROL_FRAME_RADIUS = 7;
constexpr inline int TOOLBAR_HORIZONTAL_MARGIN = 12;
constexpr inline int TAB_MIN_WIDTH = 112;
constexpr inline int TAB_MAX_WIDTH = 196;
constexpr inline QSize TOOLBAR_BUTTON_SIZE { 28, 28 };
}

// Epoch Next's light and dark chrome/panel palettes from app/shell/shell.css and dot-light/tokens.json.
Ladybird::Theme::ChromeColors light_chrome();
Ladybird::Theme::ChromeColors dark_chrome();
Ladybird::Theme::PanelColors light_panel();
Ladybird::Theme::PanelColors dark_panel();

// Epoch Next's orange accent (#ff6a2b dark, #c84f22 light) used when ColorTheme::Neutral (the default) is active.
QColor default_accent(bool dark);
QColor default_accent_fill(bool dark);
QColor default_logomark(bool dark);

// Active tab fill (color-mix(var(--fg) 5.5%, var(--bg))) and its 2 px orange top stripe.
QColor active_tab_surface(QPalette const&);
void paint_active_tab_accent(QPainter&, QRectF const& tab_body, QPainterPath const& tab_clip, QPalette const&);

// Bundled interface fonts (Geist, Geist Mono, Doto) loaded from packaged files, never system or network.
struct LoadedFonts {
    QString sans_family;
    QString mono_family;
    QString display_family;
};
LoadedFonts const& load_frame_fonts();
void install_frame_fonts();
QFont sans_font(qreal point_size = 13.0);
QFont mono_font(qreal point_size = 13.0);
QFont display_font(qreal point_size = 24.0);
QFont title_font();
void apply_location_edit_font(QLineEdit&);

// Epoch Next stylesheets appended after Ladybird's own in UI/Qt/ChromeStyle.cpp.
QString toolbar_container_style_sheet(QPalette const&);
QString location_edit_style_sheet(QPalette const&);
QString tab_widget_style_sheet(QPalette const&);

}
