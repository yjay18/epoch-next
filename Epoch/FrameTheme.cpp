/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/FrameTheme.h>
#include <Epoch/Looks.h>
#include <LibGfx/RustFFI.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <UI/Qt/ChromeStyle.h>
#include <UI/Qt/StringUtils.h>

#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QFontDatabase>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>

namespace Epoch {

static QColor rgb(QRgb value)
{
    return QColor::fromRgb(value);
}

static QColor rgba(int red, int green, int blue, qreal alpha)
{
    return QColor(red, green, blue, qRound(alpha * 255));
}

// Epoch Next Light: warm paper (#f7f5ef) and charcoal ink (#272622) from app/plugin-starters/dot-light/tokens.json.
Ladybird::Theme::ChromeColors light_chrome()
{
    return {
        .strip = rgb(0xf7f5ef),
        .toolbar = rgb(0xf7f5ef),
        .sidebar = rgb(0xefede6),
        .field = rgba(39, 38, 34, 0.035),
        .field_focused = rgb(0xfaf9f5),
        .text = rgb(0x272622),
        .muted = rgb(0x66645c),
        .icon = rgb(0x4b4942),
        .disabled = rgb(0x9b9990),
        .hover = rgba(25, 24, 20, 0.05),
        .strip_hover = rgba(25, 24, 20, 0.04),
        .separator = rgb(0xc8c6be),
        .divider = rgb(0xcac8c0),
        .warning = rgb(0xb24c2a),
        .warning_fill = rgb(0xfae2d8),
        .warning_ink = rgb(0x7d2e14),
        .frame = rgba(25, 24, 20, 0.22),
        .field_edge = rgba(25, 24, 20, 0.18),
        .active_tab_edge = Qt::transparent,
    };
}

// Epoch Next Dark: deep plate (#09090a), warm ink (#ecebe6), muted (#8b8982), soft (#c4c2bb) from app/shell/shell.css.
Ladybird::Theme::ChromeColors dark_chrome()
{
    return {
        .strip = rgb(0x09090a),
        .toolbar = rgb(0x09090a),
        .sidebar = rgb(0x0d0d0e),
        .field = rgba(236, 235, 230, 0.035),
        .field_focused = rgb(0x141416),
        .text = rgb(0xecebe6),
        .muted = rgb(0x8b8982),
        .icon = rgb(0xc4c2bb),
        .disabled = rgb(0x444340),
        .hover = rgba(255, 255, 255, 0.06),
        .strip_hover = rgba(236, 235, 230, 0.035),
        .separator = rgb(0x1f1f21),
        .divider = rgb(0x2d2d2e),
        .warning = rgb(0xff9a70),
        .warning_fill = rgb(0x3a2117),
        .warning_ink = rgb(0xffc0a4),
        .frame = rgba(255, 255, 255, 0.14),
        .field_edge = rgba(255, 255, 255, 0.09),
        .active_tab_edge = Qt::transparent,
    };
}

Ladybird::Theme::PanelColors light_panel()
{
    return {
        .surface = rgb(0xfaf9f5),
        .text = rgb(0x272622),
        .body = rgb(0x4b4942),
        .muted = rgb(0x66645c),
        .shortcut = rgb(0x66645c),
        .separator = rgb(0xd5d3cb),
        .separator_soft = rgb(0xe5e3dc),
        .control = rgba(25, 24, 20, 0.05),
        .pressed = rgba(25, 24, 20, 0.09),
        .page = rgb(0xf7f5ef),
        .edge = rgba(25, 24, 20, 0.18),
        .link = rgb(0xc84f22),
        .warning = rgb(0xb24c2a),
        .badge_background = rgba(200, 79, 34, 0.12),
        .badge_text = rgb(0x9e3c18),
        .information = rgba(200, 79, 34, 0.12),
    };
}

Ladybird::Theme::PanelColors dark_panel()
{
    return {
        .surface = rgb(0x0e0e10),
        .text = rgb(0xecebe6),
        .body = rgb(0xc4c2bb),
        .muted = rgb(0x8b8982),
        .shortcut = rgb(0x8b8982),
        .separator = rgb(0x2b2b2d),
        .separator_soft = rgb(0x1c1c1e),
        .control = rgba(255, 255, 255, 0.06),
        .pressed = rgba(255, 255, 255, 0.11),
        .page = rgb(0x09090a),
        .edge = rgba(255, 255, 255, 0.14),
        .link = rgb(0xff6a2b),
        .warning = rgb(0xff9a70),
        .badge_background = rgba(255, 106, 43, 0.16),
        .badge_text = rgb(0xff9a70),
        .information = rgba(255, 106, 43, 0.16),
    };
}

QColor default_accent(bool dark)
{
    return dark ? rgb(0xff6a2b) : rgb(0xc84f22);
}

QColor default_accent_fill(bool dark)
{
    // Both clear WCAG AA contrast with white text while staying unmistakably Epoch Next orange.
    return dark ? rgb(0xc84f22) : rgb(0xc84f22);
}

QColor default_logomark(bool dark)
{
    return default_accent(dark);
}

QColor active_tab_surface(QPalette const& palette)
{
    auto const& chrome = Ladybird::Theme::chrome(palette);
    if (Ladybird::Theme::is_private(palette))
        return chrome.toolbar;
    // Matches shell.css: color-mix(in srgb, var(--fg) 5.5%, var(--bg)).
    return Ladybird::ChromeStyle::mix(chrome.strip, chrome.text, 0.055);
}

void paint_active_tab_accent(QPainter& painter, QRectF const& tab_body, QPainterPath const& tab_clip, QPalette const& palette)
{
    // Matches shell.css: .tab[aria-selected="true"] { box-shadow: inset 0 2px var(--accent); }.
    painter.save();
    painter.setClipPath(tab_clip, Qt::IntersectClip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Ladybird::Theme::is_private(palette) ? rgb(0xd8c8ff) : Ladybird::Theme::accent());
    painter.drawRect(QRectF(tab_body.left(), tab_body.top(), tab_body.width(), 2.0));
    painter.restore();
}

static QByteArray read_bundled_font_bytes(StringView filename)
{
    auto name = QString::fromUtf8(filename.characters_without_null_termination(), static_cast<qsizetype>(filename.length()));
    if (!WebView::s_ladybird_resource_root.is_empty()) {
        auto packaged_path = qstring_from_ak_string(WebView::s_ladybird_resource_root)
            + QStringLiteral("/ladybird/about-pages/fonts/") + name;
        QFile file(packaged_path);
        if (file.open(QIODevice::ReadOnly))
            return file.readAll();
    }

#ifdef EPOCH_SOURCE_FONTS_DIR
    auto fallback_path = QStringLiteral(EPOCH_SOURCE_FONTS_DIR "/") + name;
    QFile file(fallback_path);
    if (file.open(QIODevice::ReadOnly))
        return file.readAll();
#endif
    return {};
}

static u8* allocate_qbytearray(void* context, size_t size)
{
    auto& out = *static_cast<QByteArray*>(context);
    out.resize(static_cast<qsizetype>(size));
    return reinterpret_cast<u8*>(out.data());
}

static QString register_font_file(StringView filename, bool is_woff2)
{
    auto bytes = read_bundled_font_bytes(filename);
    if (bytes.isEmpty())
        return {};

    QByteArray sfnt_bytes;
    if (is_woff2) {
        size_t error_length = 0;
        if (Gfx::FFI::woff2_rust_decode(reinterpret_cast<u8 const*>(bytes.constData()), static_cast<size_t>(bytes.size()), &sfnt_bytes, allocate_qbytearray, &error_length))
            return {};
    } else {
        sfnt_bytes = bytes;
    }

    int font_id = QFontDatabase::addApplicationFontFromData(sfnt_bytes);
    if (font_id < 0)
        return {};
    auto families = QFontDatabase::applicationFontFamilies(font_id);
    return families.isEmpty() ? QString {} : families.first();
}

LoadedFonts const& load_frame_fonts()
{
    static LoadedFonts s_fonts;
    static bool s_loaded = false;
    if (!s_loaded) {
        s_loaded = true;
        s_fonts.sans_family = register_font_file("Geist-Variable.woff2"sv, true);
        s_fonts.mono_family = register_font_file("GeistMono-Variable.woff2"sv, true);
        s_fonts.display_family = register_font_file("Doto-Variable.ttf"sv, false);
    }
    return s_fonts;
}

void install_frame_fonts()
{
    auto const& fonts = load_frame_fonts();
    if (!fonts.sans_family.isEmpty())
        QApplication::setFont(sans_font(13.0));
}

QFont sans_font(qreal point_size)
{
    auto const& fonts = load_frame_fonts();
    QFont font = fonts.sans_family.isEmpty() ? QApplication::font() : QFont(fonts.sans_family);
    font.setPixelSize(qRound(point_size));
    font.setWeight(QFont::Normal);
    font.setResolveMask(QFont::AllPropertiesResolved);
    return font;
}

QFont mono_font(qreal point_size)
{
    auto const& fonts = load_frame_fonts();
#if defined(AK_OS_MACOS)
    QFont font = fonts.mono_family.isEmpty() ? QFont(QStringLiteral("Menlo")) : QFont(fonts.mono_family);
#else
    QFont font = fonts.mono_family.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::FixedFont) : QFont(fonts.mono_family);
#endif
    font.setPixelSize(qRound(point_size));
    font.setWeight(QFont::Normal);
    font.setResolveMask(QFont::AllPropertiesResolved);
    return font;
}

QFont display_font(qreal point_size)
{
    auto const& fonts = load_frame_fonts();
    QFont font = fonts.display_family.isEmpty() ? sans_font(point_size) : QFont(fonts.display_family);
    font.setPixelSize(qRound(point_size));
    font.setResolveMask(QFont::AllPropertiesResolved);
    return font;
}

QFont title_font()
{
    // Matches shell.css: .tab .t { font-size: 13px; } in Geist.
    return sans_font(13.0);
}

void apply_location_edit_font(QLineEdit& edit)
{
    edit.setFont(mono_font(13.0));
}

static int control_radius(QPalette const& palette, int fallback)
{
    if (!Ladybird::Theme::is_private(palette)) {
        if (auto* colors = look_colors(Ladybird::Theme::is_dark(palette)))
            return colors->radius;
    }
    return fallback;
}

QString toolbar_container_style_sheet(QPalette const& palette)
{
    auto const& chrome = Ladybird::Theme::chrome(palette);
    auto divider = Ladybird::ChromeStyle::style_sheet_color(chrome.divider);
    return qformatted(R"(
QWidget#LadybirdToolbarContainer {{
    border-bottom: 1px dotted {0};
}}

QWidget#LadybirdNavigationToolbar QToolButton,
QWidget#LadybirdNavigationButtons QToolButton,
QWidget#LadybirdSidebarFooter QToolButton {{
    border-radius: {1}px;
    min-width: {2}px;
    min-height: {3}px;
}}
)",
        divider,
        control_radius(palette, FrameMetrics::CONTROL_FRAME_RADIUS),
        FrameMetrics::TOOLBAR_BUTTON_SIZE.width(),
        FrameMetrics::TOOLBAR_BUTTON_SIZE.height());
}

QString location_edit_style_sheet(QPalette const& palette)
{
    auto const& fonts = load_frame_fonts();
    auto mono_family = fonts.mono_family.isEmpty() ? QStringLiteral("monospace") : fonts.mono_family;
    auto dark = Ladybird::Theme::is_dark(palette);
    auto hover_edge = dark ? rgba(255, 255, 255, 0.15) : rgba(25, 24, 20, 0.30);
    auto focus_edge = Ladybird::Theme::accent();
    focus_edge.setAlphaF(dark ? 0.55f : 0.65f);
    // 28px content + 2px border = 30px total compact .term height.
    auto content_height = FrameMetrics::LOCATION_EDIT_HEIGHT - 2;

    return qformatted(R"(
QLineEdit#LadybirdLocationEdit {{
    font-family: "{0}";
    font-size: 13px;
    border-radius: {1}px;
    min-height: {2}px;
    max-height: {2}px;
    padding: 0 10px;
}}

QLineEdit#LadybirdLocationEdit[fieldHovered="true"] {{
    border-color: {3};
}}

QLineEdit#LadybirdLocationEdit:focus {{
    border-color: {4};
}}

QToolButton#LadybirdLocationZoomIndicator {{
    font-family: "{0}";
    font-size: 11px;
}}
)",
        mono_family,
        control_radius(palette, FrameMetrics::LOCATION_EDIT_CORNER_RADIUS),
        content_height,
        Ladybird::ChromeStyle::style_sheet_color(hover_edge),
        Ladybird::ChromeStyle::style_sheet_color(focus_edge));
}

QString tab_widget_style_sheet(QPalette const& palette)
{
    auto const& fonts = load_frame_fonts();
    auto sans_family = fonts.sans_family.isEmpty() ? QStringLiteral("sans-serif") : fonts.sans_family;
    return qformatted(R"(
QWidget#LadybirdTabStrip {{
    font-family: "{0}";
    font-size: 13px;
}}

QToolButton#LadybirdNewTabButton,
QPushButton#LadybirdTabButton {{
    border-radius: {1}px;
}}
)",
        sans_family,
        control_radius(palette, FrameMetrics::CONTROL_FRAME_RADIUS));
}

}
