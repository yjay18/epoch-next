/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/Array.h>
#include <AK/Span.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <Dot/FrameIcons.h>
#include <UI/Qt/Theme.h>

#include <QIconEngine>
#include <QPainter>
#include <QPointF>
#include <QtMath>

namespace Dot {

namespace {

struct GridDot {
    qreal x;
    qreal y;
};

constexpr qreal DOT_GRID_SIZE = 14.0;
constexpr qreal DOT_GRID_RADIUS = 0.85;

// Exact 7x7 LED-grid icons copied from Electron Dot's app/shell/index.html (<symbol id="g-...">).
constexpr auto DOTS_BACK = to_array<GridDot>({
    { 9, 1 }, { 7, 3 }, { 5, 5 }, { 3, 7 }, { 5, 9 }, { 7, 11 }, { 9, 13 },
});

constexpr auto DOTS_FORWARD = to_array<GridDot>({
    { 5, 1 }, { 7, 3 }, { 9, 5 }, { 11, 7 }, { 9, 9 }, { 7, 11 }, { 5, 13 },
});

constexpr auto DOTS_RELOAD = to_array<GridDot>({
    { 5, 1 }, { 7, 1 }, { 9, 1 },
    { 3, 3 }, { 11, 3 }, { 13, 3 },
    { 1, 5 }, { 9, 5 }, { 11, 5 }, { 13, 5 },
    { 1, 7 }, { 1, 9 },
    { 3, 11 }, { 11, 11 },
    { 5, 13 }, { 7, 13 }, { 9, 13 },
});

constexpr auto DOTS_STOP = to_array<GridDot>({
    { 3, 3 }, { 5, 5 }, { 7, 7 }, { 9, 9 }, { 11, 11 },
    { 11, 3 }, { 9, 5 }, { 5, 9 }, { 3, 11 },
});

constexpr auto DOTS_CLOSE = to_array<GridDot>({
    { 2, 2 }, { 4, 4 }, { 6, 6 }, { 8, 8 }, { 10, 10 }, { 12, 12 },
    { 12, 2 }, { 10, 4 }, { 8, 6 }, { 6, 8 }, { 4, 10 }, { 2, 12 },
});

constexpr auto DOTS_PLUS = to_array<GridDot>({
    { 7, 1 }, { 7, 3 }, { 7, 5 }, { 7, 7 }, { 7, 9 }, { 7, 11 }, { 7, 13 },
    { 1, 7 }, { 3, 7 }, { 5, 7 }, { 9, 7 }, { 11, 7 }, { 13, 7 },
});

// Electron Dot's #tabSearchBtn uses g-tabs (downward dotted chevron), symmetric around x = 7.
constexpr auto DOTS_TABS = to_array<GridDot>({
    { 3, 5 }, { 5, 7 }, { 7, 9 }, { 9, 7 }, { 11, 5 },
});

constexpr auto DOTS_CHEVRON_UP = to_array<GridDot>({
    { 3, 9 }, { 5, 7 }, { 7, 5 }, { 9, 7 }, { 11, 9 },
});

constexpr auto DOTS_STAR = to_array<GridDot>({
    { 7, 1 },
    { 5, 3 }, { 9, 3 },
    { 1, 5 }, { 5, 5 }, { 9, 5 }, { 13, 5 },
    { 3, 7 }, { 11, 7 },
    { 5, 9 }, { 7, 9 }, { 9, 9 },
    { 3, 11 }, { 5, 11 }, { 9, 11 }, { 11, 11 },
});

constexpr auto DOTS_STAR_FILLED = to_array<GridDot>({
    { 7, 1 },
    { 5, 3 }, { 7, 3 }, { 9, 3 },
    { 1, 5 }, { 3, 5 }, { 5, 5 }, { 7, 5 }, { 9, 5 }, { 11, 5 }, { 13, 5 },
    { 3, 7 }, { 5, 7 }, { 7, 7 }, { 9, 7 }, { 11, 7 },
    { 5, 9 }, { 7, 9 }, { 9, 9 },
    { 3, 11 }, { 5, 11 }, { 9, 11 }, { 11, 11 },
});

constexpr auto DOTS_SEARCH = to_array<GridDot>({
    { 5, 1 }, { 3, 2 }, { 1, 4 }, { 1, 6 }, { 3, 8 }, { 5, 9 },
    { 7, 8 }, { 9, 6 }, { 9, 4 }, { 7, 2 },
    { 9, 9 }, { 11, 11 }, { 13, 13 },
});

constexpr auto DOTS_DIALS = to_array<GridDot>({
    { 2, 3 }, { 4, 3 }, { 8, 3 }, { 10, 3 }, { 12, 3 }, { 6, 2 }, { 6, 4 },
    { 2, 7 }, { 4, 7 }, { 6, 7 }, { 10, 7 }, { 12, 7 }, { 8, 6 }, { 8, 8 },
    { 2, 11 }, { 6, 11 }, { 8, 11 }, { 10, 11 }, { 12, 11 }, { 4, 10 }, { 4, 12 },
});

constexpr auto DOTS_SHIELD = to_array<GridDot>({
    { 3, 2 }, { 5, 2 }, { 7, 1 }, { 9, 2 }, { 11, 2 },
    { 3, 4 }, { 11, 4 },
    { 3, 6 }, { 11, 6 },
    { 4, 8 }, { 10, 8 },
    { 5, 10 }, { 9, 10 },
    { 7, 12 },
});

constexpr auto DOTS_SIDEBAR = to_array<GridDot>({
    { 2, 2 }, { 4, 2 }, { 6, 2 }, { 8, 2 }, { 10, 2 }, { 12, 2 },
    { 2, 4 }, { 6, 4 }, { 12, 4 },
    { 2, 6 }, { 6, 6 }, { 12, 6 },
    { 2, 8 }, { 6, 8 }, { 12, 8 },
    { 2, 10 }, { 6, 10 }, { 12, 10 },
    { 2, 12 }, { 4, 12 }, { 6, 12 }, { 8, 12 }, { 10, 12 }, { 12, 12 },
});

constexpr auto DOTS_SOUND = to_array<GridDot>({
    { 1, 5 }, { 1, 7 }, { 1, 9 },
    { 3, 5 }, { 3, 9 },
    { 5, 3 }, { 5, 11 },
    { 7, 1 }, { 7, 3 }, { 7, 5 }, { 7, 7 }, { 7, 9 }, { 7, 11 }, { 7, 13 },
    { 11, 5 }, { 11, 7 }, { 11, 9 },
    { 13, 3 }, { 13, 5 }, { 13, 7 }, { 13, 9 }, { 13, 11 },
});

constexpr auto DOTS_MUTED = to_array<GridDot>({
    { 1, 5 }, { 1, 7 }, { 1, 9 },
    { 3, 5 }, { 3, 9 },
    { 5, 3 }, { 5, 11 },
    { 7, 1 }, { 7, 3 }, { 7, 5 }, { 7, 7 }, { 7, 9 }, { 7, 11 }, { 7, 13 },
    { 9, 5 }, { 13, 5 }, { 11, 7 }, { 9, 9 }, { 13, 9 },
});

constexpr auto DOTS_CHAT = to_array<GridDot>({
    { 3, 1 }, { 5, 1 }, { 7, 1 }, { 9, 1 }, { 11, 1 },
    { 1, 3 }, { 13, 3 },
    { 1, 5 }, { 5, 5 }, { 7, 5 }, { 9, 5 }, { 13, 5 },
    { 1, 7 }, { 13, 7 },
    { 3, 9 }, { 5, 9 }, { 7, 9 }, { 9, 9 }, { 11, 9 },
    { 3, 11 }, { 1, 13 },
});

// Drawn on the same 14x14 (7x7 LED) grid for Ladybird controls that Electron Dot has no symbol for.
constexpr auto DOTS_GLOBE = to_array<GridDot>({
    { 5, 1 }, { 7, 1 }, { 9, 1 },
    { 3, 3 }, { 7, 3 }, { 11, 3 },
    { 1, 5 }, { 5, 5 }, { 7, 5 }, { 9, 5 }, { 13, 5 },
    { 1, 7 }, { 3, 7 }, { 5, 7 }, { 7, 7 }, { 9, 7 }, { 11, 7 }, { 13, 7 },
    { 1, 9 }, { 5, 9 }, { 7, 9 }, { 9, 9 }, { 13, 9 },
    { 3, 11 }, { 7, 11 }, { 11, 11 },
    { 5, 13 }, { 7, 13 }, { 9, 13 },
});

constexpr auto DOTS_DOWNLOAD = to_array<GridDot>({
    { 7, 1 }, { 7, 3 }, { 7, 5 }, { 7, 7 }, { 7, 9 },
    { 3, 5 }, { 5, 7 }, { 9, 7 }, { 11, 5 },
    { 1, 11 }, { 1, 13 }, { 3, 13 }, { 5, 13 }, { 7, 13 }, { 9, 13 }, { 11, 13 }, { 13, 13 }, { 13, 11 },
});

constexpr auto DOTS_HOME = to_array<GridDot>({
    { 7, 1 },
    { 5, 3 }, { 9, 3 },
    { 3, 5 }, { 11, 5 },
    { 1, 7 }, { 3, 7 }, { 11, 7 }, { 13, 7 },
    { 3, 9 }, { 11, 9 },
    { 3, 11 }, { 7, 11 }, { 11, 11 },
    { 3, 13 }, { 5, 13 }, { 7, 13 }, { 9, 13 }, { 11, 13 },
});

constexpr auto DOTS_DOUBLE_CHEVRON_RIGHT = to_array<GridDot>({
    { 3, 3 }, { 5, 5 }, { 7, 7 }, { 5, 9 }, { 3, 11 },
    { 7, 3 }, { 9, 5 }, { 11, 7 }, { 9, 9 }, { 7, 11 },
});

constexpr auto DOTS_WARNING = to_array<GridDot>({
    { 7, 1 },
    { 5, 3 }, { 9, 3 },
    { 5, 5 }, { 7, 5 }, { 9, 5 },
    { 3, 7 }, { 7, 7 }, { 11, 7 },
    { 3, 9 }, { 11, 9 },
    { 1, 11 }, { 7, 11 }, { 13, 11 },
    { 1, 13 }, { 3, 13 }, { 5, 13 }, { 7, 13 }, { 9, 13 }, { 11, 13 }, { 13, 13 },
});

QPixmap render_dot_pixmap(ReadonlySpan<GridDot> dots, bool mirror_x, QColor color, qreal device_pixel_ratio, int logical_size)
{
    auto canvas_size = Ladybird::physical_size_for_device_pixel_ratio({ logical_size, logical_size }, device_pixel_ratio);
    QPixmap pixmap(canvas_size);
    pixmap.setDevicePixelRatio(device_pixel_ratio);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);

    auto opaque = color;
    opaque.setAlpha(255);
    painter.setPen(Qt::NoPen);
    painter.setBrush(opaque);

    // Paint in physical pixels so symmetric grids mirror with zero pixel drift at 1x, 2x, and 3x.
    painter.scale(1.0 / device_pixel_ratio, 1.0 / device_pixel_ratio);
    auto side = static_cast<qreal>(min(canvas_size.width(), canvas_size.height()));
    auto scale = side / DOT_GRID_SIZE;
    auto radius = max(0.7, DOT_GRID_RADIUS * scale);
    auto offset_x = (canvas_size.width() - side) / 2.0;
    auto offset_y = (canvas_size.height() - side) / 2.0;

    for (auto const& dot : dots) {
        auto gx = mirror_x ? (DOT_GRID_SIZE - dot.x) : dot.x;
        painter.drawEllipse(QPointF(offset_x + (gx * scale), offset_y + (dot.y * scale)), radius, radius);
    }

    if (color.alpha() != 255) {
        painter.resetTransform();
        painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        painter.fillRect(QRect(QPoint(), pixmap.size()), QColor(0, 0, 0, color.alpha()));
    }
    return pixmap;
}

class DotSiteSettingsIconEngine final : public QIconEngine {
public:
    AK_ALLOC_WITH_KMALLOC;

    DotSiteSettingsIconEngine(QColor normal, QColor active, QColor disabled, qreal knob_travel)
        : m_normal(normal)
        , m_active(active)
        , m_disabled(disabled)
        , m_knob_travel(knob_travel)
    {
    }

    virtual QIconEngine* clone() const override
    {
        return new DotSiteSettingsIconEngine(m_normal, m_active, m_disabled, m_knob_travel);
    }

    virtual QSize actualSize(QSize const& size, QIcon::Mode, QIcon::State) override
    {
        auto side = min(size.width(), size.height());
        return { side, side };
    }

    virtual QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override
    {
        return { QSize(Ladybird::CHROME_ICON_CANVAS_SIZE, Ladybird::CHROME_ICON_CANVAS_SIZE) };
    }

    virtual QPixmap pixmap(QSize const& size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1);
    }

    virtual QPixmap scaledPixmap(QSize const& size, QIcon::Mode mode, QIcon::State, qreal scale) override
    {
        auto side = min(size.width(), size.height());
        if (side <= 0)
            return {};
        auto color = mode == QIcon::Disabled ? m_disabled : (mode == QIcon::Active || mode == QIcon::Selected ? m_active : m_normal);
        Vector<GridDot> dots;
        dots.ensure_capacity(DOTS_DIALS.size());
        auto add_row = [&](qreal y, qreal knob_x) {
            for (qreal x = 2; x <= 12; x += 2) {
                if (abs(x - knob_x) < 1.5)
                    continue;
                dots.append({ x, y });
            }
            dots.append({ knob_x, y - 1 });
            dots.append({ knob_x, y + 1 });
        };
        add_row(3, 6.0 + (4.0 * m_knob_travel));
        add_row(7, 8.0 - (4.0 * m_knob_travel));
        add_row(11, 4.0 + (4.0 * m_knob_travel));
        return render_dot_pixmap(dots.span(), false, color, scale, side);
    }

    virtual void paint(QPainter* painter, QRect const& rect, QIcon::Mode mode, QIcon::State state) override
    {
        auto side = min(rect.width(), rect.height());
        auto dpr = painter->device() ? painter->device()->devicePixelRatio() : 1.0;
        auto pix = scaledPixmap({ side, side }, mode, state, dpr);
        auto pos = rect.topLeft() + QPoint((rect.width() - side) / 2, (rect.height() - side) / 2);
        painter->drawPixmap(pos, pix);
    }

private:
    QColor m_normal;
    QColor m_active;
    QColor m_disabled;
    qreal m_knob_travel { 0 };
};

}

QPixmap try_create_chrome_icon_pixmap(Ladybird::ChromeIcon icon, QColor color, qreal device_pixel_ratio, int logical_size)
{
    ReadonlySpan<GridDot> dots;
    bool mirror_x = false;

    switch (icon) {
    case Ladybird::ChromeIcon::Back:
        dots = DOTS_BACK.span();
        break;
    case Ladybird::ChromeIcon::Forward:
        dots = DOTS_FORWARD.span();
        break;
    case Ladybird::ChromeIcon::Reload:
        dots = DOTS_RELOAD.span();
        break;
    case Ladybird::ChromeIcon::Stop:
    case Ladybird::ChromeIcon::TabClose:
        dots = DOTS_STOP.span();
        break;
    case Ladybird::ChromeIcon::Close:
    case Ladybird::ChromeIcon::WindowClose:
        dots = DOTS_CLOSE.span();
        break;
    case Ladybird::ChromeIcon::NewTab:
        dots = DOTS_PLUS.span();
        break;
    case Ladybird::ChromeIcon::AllTabs:
    case Ladybird::ChromeIcon::ChevronDown:
        dots = DOTS_TABS.span();
        break;
    case Ladybird::ChromeIcon::ChevronUp:
        dots = DOTS_CHEVRON_UP.span();
        break;
    case Ladybird::ChromeIcon::Star:
    case Ladybird::ChromeIcon::Bookmarks:
        dots = DOTS_STAR.span();
        break;
    case Ladybird::ChromeIcon::StarFilled:
        dots = DOTS_STAR_FILLED.span();
        break;
    case Ladybird::ChromeIcon::Search:
        dots = DOTS_SEARCH.span();
        break;
    case Ladybird::ChromeIcon::SiteSettings:
        dots = DOTS_DIALS.span();
        break;
    case Ladybird::ChromeIcon::ContentBlocking:
        dots = DOTS_SHIELD.span();
        break;
    case Ladybird::ChromeIcon::Sidebar:
        dots = DOTS_SIDEBAR.span();
        break;
    case Ladybird::ChromeIcon::SidebarRight:
        dots = DOTS_SIDEBAR.span();
        mirror_x = true;
        break;
    case Ladybird::ChromeIcon::Volume:
        dots = DOTS_SOUND.span();
        break;
    case Ladybird::ChromeIcon::VolumeMuted:
        dots = DOTS_MUTED.span();
        break;
    case Ladybird::ChromeIcon::Feedback:
        dots = DOTS_CHAT.span();
        break;
    case Ladybird::ChromeIcon::Globe:
    case Ladybird::ChromeIcon::Network:
        dots = DOTS_GLOBE.span();
        break;
    case Ladybird::ChromeIcon::Download:
        dots = DOTS_DOWNLOAD.span();
        break;
    case Ladybird::ChromeIcon::Home:
        dots = DOTS_HOME.span();
        break;
    case Ladybird::ChromeIcon::DoubleChevronRight:
        dots = DOTS_DOUBLE_CHEVRON_RIGHT.span();
        break;
    case Ladybird::ChromeIcon::Warning:
        dots = DOTS_WARNING.span();
        break;
    default:
        return {};
    }

    return render_dot_pixmap(dots, mirror_x, color, device_pixel_ratio, logical_size);
}

QIcon create_site_settings_icon(QPalette const& palette, qreal knob_travel)
{
    auto const& chrome = Ladybird::Theme::chrome(palette);
    return QIcon(new DotSiteSettingsIconEngine(chrome.muted, chrome.icon, chrome.disabled, knob_travel));
}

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
