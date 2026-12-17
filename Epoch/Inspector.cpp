/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Inspector.h>
#include <Epoch/Inspector/Read.h>
#include <Epoch/LiveTile.h>
#include <Epoch/Watch/Watch.h>
#include <LibGfx/ShareableBitmap.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

namespace {

JsonArray channels(QRgb pixel)
{
    JsonArray rgb;
    rgb.must_append(qRed(pixel));
    rgb.must_append(qGreen(pixel));
    rgb.must_append(qBlue(pixel));
    return rgb;
}

JsonArray point(QPoint pixel)
{
    JsonArray pair;
    pair.must_append(pixel.x());
    pair.must_append(pixel.y());
    return pair;
}

// The surface belongs entirely to Qt. It never injects a picker into a site.
// Capture one displayed frame, then keep the native bitmap for the lifetime of
// the tool. A site's renderer cannot read the bitmap or the resulting values.
class Inspector final : public QWidget {
public:
    Inspector(WebContentView& view, Tab& tab, StringView tool, Optional<Watch::Picker> picker = {}, Optional<JsonObject> source = {}, QRect initial = {})
        : QWidget(&view)
        , m_view(&view)
        , m_address(view.url())
        , m_pid(view.web_content_pid())
        , m_zoom(view.zoom_level())
        , m_density(view.device_pixel_ratio())
        , m_ruler(tool.is_one_of("ruler"sv, "tile"sv, "ocr"sv))
        , m_tile(tool == "tile"sv)
        , m_watch(AK::move(picker))
        , m_source(AK::move(source))
    {
        setObjectName(m_watch.has_value() ? "epochWatchPicker" : "epochInspector");
        setAccessibleName(m_watch.has_value() ? "Choose a value to watch" : m_source.has_value() ? "Select text to read" : m_tile ? "Select a live tile" : m_ruler ? "Measure in CSS pixels"
                                                                  : "Pick a page color");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setAttribute(Qt::WA_NoMousePropagation);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setCursor(m_watch.has_value() ? Qt::CrossCursor : Qt::BlankCursor);
        setGeometry(view.rect());
        hide();
        view.installEventFilter(this);
        connect(&tab, &Tab::url_changed, this, [this] { dismiss(); });
        connect(&tab, &Tab::loading_changed, this, [this] { dismiss(); });
        connect(&view, &WebContentView::crash_overlay_changed, this, [this] { dismiss(); });
        QTimer::singleShot(2500, this, [this] {
            if (!m_done && m_frame.isNull())
                unavailable();
        });
        view.take_frame_snapshot([self = QPointer<Inspector>(this), initial](Optional<Gfx::ShareableBitmap> frame) {
            if (!self || self->m_done)
                return;
            if (!self->valid())
                return self->dismiss();
            auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
            if (!bitmap || bitmap->width() < 1 || bitmap->height() < 1
                || qAbs(bitmap->width() - self->width() * self->m_density) > 2
                || qAbs(bitmap->height() - self->height() * self->m_density) > 2)
                return self->unavailable();
            self->m_snapshot = AK::move(frame);
            self->m_frame = QImage(bitmap->scanline_u8(0), bitmap->width(), bitmap->height(), bitmap->pitch(), QImage::Format_RGB32);
            auto pointer = self->mapFromGlobal(QCursor::pos());
            self->m_point = self->pixels(self->rect().contains(pointer) ? pointer : self->rect().center());
            if (self->m_source.has_value() && !initial.isEmpty()) {
                self->m_anchor = self->clamp(initial.topLeft());
                self->m_point = self->clamp(initial.bottomRight() + QPoint { 1, 1 });
                self->m_pinned = true;
            }
            self->m_view->add_floating_surface(*self, WebContentView::FloatingSurfaceStay::UntilDismissed);
            self->refresh();
            self->show();
            self->raise();
            self->setFocus(Qt::ShortcutFocusReason);
        });
    }

    void dismiss(bool focus = false)
    {
        if (m_done)
            return;
        m_done = true;
        hide();
        if (m_view) {
            m_view->removeEventFilter(this);
            m_view->remove_floating_surface(*this);
            if (focus && valid())
                m_view->setFocus(Qt::OtherFocusReason);
        }
        // Never keep a snapshot behind an inactive tab.
        m_frame = {};
        m_snapshot.clear();
        setObjectName({});
        deleteLater();
    }

private:
    bool valid() const
    {
        if (!m_view || !m_view->isVisible() || m_view->is_loading() || m_view->url() != m_address
            || m_view->web_content_pid() != m_pid || m_view->rect() != geometry()
            || m_view->zoom_level() != m_zoom || m_view->device_pixel_ratio() != m_density)
            return false;
        auto* host = qobject_cast<BrowserWindow*>(m_view->window());
        return host && host->current_tab() && &host->view() == m_view.data();
    }

    void unavailable()
    {
        if (valid())
            show_epoch_notice(*m_view, "The page frame isn’t ready. Try again when the page settles.");
        dismiss();
    }

    bool eventFilter(QObject* object, QEvent* e) override
    {
        if (object == m_view && (e->type() == QEvent::Hide || e->type() == QEvent::Resize || e->type() == QEvent::DevicePixelRatioChange))
            dismiss();
        return QWidget::eventFilter(object, e);
    }

    void focusOutEvent(QFocusEvent* event) override
    {
        QWidget::focusOutEvent(event);
        dismiss();
    }

    QPoint clamp(QPoint raw) const
    {
        int edge = m_ruler ? 0 : 1;
        return { qBound(0, raw.x(), m_frame.width() - edge), qBound(0, raw.y(), m_frame.height() - edge) };
    }

    QPoint pixels(QPointF p) const
    {
        return clamp({ qFloor(p.x() * m_density), qFloor(p.y() * m_density) });
    }

    QPointF logical(QPoint pixel) const
    {
        auto center = m_ruler ? 0. : .5;
        return { (pixel.x() + center) / m_density, (pixel.y() + center) / m_density };
    }

    QString field(StringView name) const
    {
        return qstring_from_ak_string(m_readout.get_string(name).value_or(String {}));
    }

    void refresh()
    {
        if (m_done || m_frame.isNull() || !valid())
            return dismiss();
        if (m_watch.has_value())
            return m_watch->hover(*this, logical(m_point));
        JsonObject query;
        if (m_ruler) {
            query.set("start"sv, point(m_anchor.value_or(m_point)));
            query.set("end"sv, point(m_point));
            query.set("frame"sv, point({ m_frame.width(), m_frame.height() }));
            query.set("density"sv, m_density);
            query.set("zoom"sv, m_zoom);
        } else {
            query.set("rgb"sv, channels(m_frame.pixel(m_point)));
            if (m_reference.has_value())
                query.set("reference"sv, channels(*m_reference));
            constexpr StringView formats[] { "hex"sv, "rgb"sv, "hsl"sv };
            query.set("format"sv, formats[m_format]);
        }
        auto reply = Epoch::answer(m_ruler ? "inspect:region"sv : "inspect:pixel"sv, AK::move(query));
        if (!reply.has_value() || !reply->is_object())
            return unavailable();
        m_readout = reply->as_object();
        setAccessibleDescription(m_ruler ? field("size"sv) + "  " + field("origin"sv)
                                         : field("copy"sv) + "  " + field("contrast"sv));
        auto shape = m_pinned ? Qt::CrossCursor : Qt::BlankCursor;
        if (cursor().shape() != shape)
            setCursor(shape);
        position_readout();
    }

    void finish()
    {
        if (!valid())
            return dismiss();
        if (m_watch.has_value()) {
            if (!m_watch->selected.has_value())
                return;
            dismiss(true);
            if (m_view)
                m_watch->confirm(*m_view);
            return;
        }
        if (m_source.has_value()) {
            auto crop = m_readout.get_object("selection"sv);
            if (!crop.has_value() || crop->has("error"sv))
                return;
            QRect selected { crop->get_integer<int>("x"sv).value_or(-1), crop->get_integer<int>("y"sv).value_or(-1),
                crop->get_integer<int>("width"sv).value_or(0), crop->get_integer<int>("height"sv).value_or(0) };
            if (selected.isEmpty() || !m_frame.rect().contains(selected))
                return;
            auto image = m_frame.copy(selected);
            dismiss(true);
            if (m_view)
                TextLens::recognize(*m_view, m_source.release_value(), AK::move(image));
            return;
        }
        if (m_tile) {
            auto crop = m_readout.get_object("tile"sv);
            if (!crop.has_value() || crop->has("error"sv))
                return;
            Gfx::IntSize frame { m_frame.width(), m_frame.height() };
            dismiss(true);
            if (m_view)
                pin_epoch_tile(*m_view, frame, *crop);
            return;
        }
        auto value = field("copy"sv);
        if (value.isEmpty())
            return;
        QApplication::clipboard()->setText(value);
        dismiss(true);
        if (m_view)
            show_epoch_notice(*m_view, QStringLiteral("Copied  %1").arg(value));
    }

    void pin()
    {
        if (m_watch.has_value())
            return;
        if (m_ruler) {
            if (!m_anchor.has_value() || m_pinned) {
                m_anchor = m_point;
                m_pinned = false;
            } else {
                m_pinned = true;
            }
        } else {
            auto color = m_frame.pixel(m_point);
            if (m_reference == color)
                m_reference.clear();
            else
                m_reference = color;
        }
        refresh();
    }

    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::RightButton)
            return dismiss(true);
        if (e->button() != Qt::LeftButton || m_done)
            return;
        m_point = pixels(e->position());
        if (m_ruler) {
            m_anchor = m_point;
            m_pinned = false;
        }
        refresh();
    }

    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_done || m_pinned)
            return;
        auto p = pixels(e->position());
        if (p != m_point) {
            m_point = p;
            refresh();
        }
    }

    void mouseReleaseEvent(QMouseEvent* e) override
    {
        if (e->button() != Qt::LeftButton || m_done)
            return;
        m_point = pixels(e->position());
        if (m_ruler) {
            m_pinned = m_anchor.has_value() && m_point != *m_anchor;
            return refresh();
        }
        if (!m_watch.has_value() && e->modifiers() & Qt::ShiftModifier)
            return pin();
        refresh();
        if (!m_done)
            finish();
    }

    void wheelEvent(QWheelEvent* event) override { event->accept(); }
    void contextMenuEvent(QContextMenuEvent* event) override { event->accept(); }

    bool event(QEvent* e) override
    {
        if (m_watch.has_value() && e->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(e);
            if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
                m_watch->step(*this, key->key() == Qt::Key_Backtab || key->modifiers() & Qt::ShiftModifier);
                return true;
            }
        }
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(e)->key() == Qt::Key_Tab) {
            if (!m_ruler) {
                m_format = (m_format + 1) % 3;
                refresh();
            }
            return true;
        }
        return QWidget::event(e);
    }

    void keyPressEvent(QKeyEvent* e) override
    {
        if (m_done)
            return;
        if (!m_tile && !m_source.has_value() && !m_watch.has_value() && e->matches(QKeySequence::Copy))
            return finish();
        QPoint delta;
        switch (e->key()) {
        case Qt::Key_Escape:
            return dismiss(true);
        case Qt::Key_Return:
        case Qt::Key_Enter:
            return finish();
        case Qt::Key_Space:
            return pin();
        case Qt::Key_Backspace:
            m_reference.clear();
            m_anchor.clear();
            m_pinned = false;
            return refresh();
        case Qt::Key_Left:
            delta = { -1, 0 };
            break;
        case Qt::Key_Right:
            delta = { 1, 0 };
            break;
        case Qt::Key_Up:
            delta = { 0, -1 };
            break;
        case Qt::Key_Down:
            delta = { 0, 1 };
            break;
        default:
            return;
        }
        m_point = clamp(m_point + delta * ((e->modifiers() & Qt::ShiftModifier) ? 10 : 1));
        refresh();
    }

    static void glass(QPainter& painter, QRect const& rect)
    {
        painter.setPen(Qt::NoPen);
        for (int i = 4; i > 0; --i) {
            painter.setBrush(QColor(0, 0, 0, 9));
            painter.drawRoundedRect(rect.adjusted(-i, 1 - i, i, 2 + i), 15, 15);
        }
        painter.setBrush(QColor("#1c2026"));
        painter.setPen(QColor(255, 255, 255, 55));
        painter.drawRoundedRect(QRectF(rect).adjusted(.5, .5, -.5, -.5), 12, 12);
    }

    static void label(QPainter& painter, QRect rect, QString const& value, int pixels, QColor color, QFont::Weight weight = QFont::Normal, Qt::Alignment align = Qt::AlignLeft)
    {
        auto font = painter.font();
        font.setPixelSize(pixels);
        font.setWeight(weight);
        painter.setFont(font);
        painter.setPen(color);
        painter.drawText(rect, align | Qt::AlignVCenter, painter.fontMetrics().elidedText(value, Qt::ElideRight, rect.width()));
    }

    void lens(QPainter& painter, QPoint origin)
    {
        painter.save();
        painter.translate(origin);
        QPainterPath edge;
        edge.addRoundedRect(QRectF(0, 0, 81, 81), 7, 7);
        painter.setClipPath(edge);
        painter.setRenderHint(QPainter::Antialiasing, false);
        for (int y = 0; y < 9; ++y) {
            for (int x = 0; x < 9; ++x) {
                auto p = m_point + QPoint(x - 4, y - 4);
                auto color = m_frame.rect().contains(p) ? QColor::fromRgb(m_frame.pixel(p)) : QColor("#383e47");
                painter.fillRect(x * 9, y * 9, 9, 9, color);
            }
        }
        painter.setPen(QColor(0, 0, 0, 44));
        for (int i = 1; i < 9; ++i) {
            painter.drawLine(i * 9, 0, i * 9, 81);
            painter.drawLine(0, i * 9, 81, i * 9);
        }
        painter.setPen(Qt::black);
        painter.drawRect(34, 34, 12, 12);
        painter.drawRect(36, 36, 8, 8);
        painter.setPen(Qt::white);
        painter.drawRect(35, 35, 10, 10);
        painter.restore();
    }

    void paintEvent(QPaintEvent*) override
    {
        if (m_done || m_frame.isNull())
            return;
        QPainter p(this);
        p.drawImage(rect(), m_frame);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_watch.has_value())
            return m_watch->paint(p, rect());
        auto cursor = logical(m_point);
        auto light = QColor("#f9f8f6");
        auto secondary = QColor("#bdc6d3");
        auto accent = QColor("#ffac72");
        bool measured = m_ruler && m_anchor.has_value();
        if (measured) {
            auto box = QRectF(logical(*m_anchor), cursor).normalized();
            QPainterPath shade;
            shade.addRect(rect());
            shade.addRect(box);
            p.fillPath(shade, QColor(11, 17, 28, 92));
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor("#17191f"), 3));
            p.drawRect(box);
            p.setPen(QPen(accent, 1.5));
            p.drawRect(box);
            p.setPen(QPen(QColor("#272a2e"), 1));
            p.setBrush(accent);
            for (auto corner : { box.topLeft(), box.topRight(), box.bottomLeft(), box.bottomRight() })
                p.drawEllipse(corner, 3., 3.);
        }
        if (!m_pinned) {
            p.setBrush(Qt::NoBrush);
            for (int i = 0; i < 2; ++i) {
                p.setPen(QPen(i ? Qt::white : Qt::black, i ? 1. : 3.));
                p.drawLine(cursor - QPointF(15, 0), cursor - QPointF(4, 0));
                p.drawLine(cursor + QPointF(4, 0), cursor + QPointF(15, 0));
                p.drawLine(cursor - QPointF(0, 15), cursor - QPointF(0, 4));
                p.drawLine(cursor + QPointF(0, 4), cursor + QPointF(0, 15));
                p.drawEllipse(cursor, 3.5, 3.5);
            }
        }

        auto const& card = m_card;
        auto w = card.width();
        glass(p, card);
        p.save();
        p.translate(card.topLeft());
        if (m_ruler) {
            label(p, { 14, 10, w - 28, 19 }, m_source.has_value() ? QStringLiteral("Text lens") : m_tile ? QStringLiteral("Live tile") : field("origin"sv), 12, accent, QFont::Medium);
            label(p, { 14, 28, w - 28, 28 }, field("size"sv), 17, light, QFont::DemiBold);
            auto detail = field("device"sv);
            if (m_tile || m_source.has_value()) {
                auto region = m_readout.get_object(m_tile ? "tile"sv : "selection"sv);
                if (region.has_value() && region->has("error"sv))
                    detail = qstring_from_ak_string(region->get_string("error"sv).value_or(String {}));
            }
            label(p, { 14, 56, w - 28, 21 }, detail, 12, secondary);
        } else {
            auto left = 14;
            if (w >= 300) {
                lens(p, { 13, 13 });
                left = 108;
            }
            auto room = w - left - 12;
            p.setPen(QColor(255, 255, 255, 80));
            p.setBrush(QColor::fromRgb(m_frame.pixel(m_point)));
            p.drawRoundedRect(QRectF(left, 14, 16, 16), 4, 4);
            label(p, { left + 23, 11, room - 23, 21 }, field("format"sv), 11, secondary, QFont::DemiBold);
            label(p, { left, 32, room, 25 }, field("copy"sv), m_format == 0 ? 18 : 13, light, QFont::DemiBold);
            label(p, { left, 56, room, 20 }, field("detail"sv), 12, secondary);
            if (m_reference.has_value()) {
                p.setPen(QColor(255, 255, 255, 80));
                p.setBrush(QColor::fromRgb(*m_reference));
                p.drawRoundedRect(QRectF(left, 81, 12, 12), 3, 3);
                label(p, { left + 19, 76, room - 19, 22 }, field("contrast"sv), 12, accent, QFont::Medium);
            } else {
                label(p, { left, 76, room, 21 }, "Space to compare", 12, accent, QFont::Medium);
            }
        }
        p.restore();

        if (!m_hint.isEmpty()) {
            glass(p, m_hint);
            label(p, m_hint.adjusted(8, 0, -8, 0), m_guide, 12, light, QFont::Medium, Qt::AlignHCenter);
        }
    }

    void position_readout()
    {
        // Flip the readout at the edges so the sampled pixel remains visible.
        auto w = qMin(width() - 16, m_ruler ? 226 : 306);
        auto h = m_ruler ? 88 : 108;
        auto at = logical(m_point).toPoint();
        auto x = at.x() + 22 + w <= width() - 8 ? at.x() + 22 : at.x() - w - 22;
        auto y = at.y() + 22 + h <= height() - 8 ? at.y() + 22 : at.y() - h - 22;
        QRect card(qBound(8, x, width() - 8 - w), qBound(8, y, height() - 8 - h), w, h);
        if (m_ruler && m_anchor.has_value()) {
            auto box = QRectF(logical(*m_anchor), logical(m_point)).normalized().toAlignedRect();
            if (card.intersects(box)) {
                if (box.right() + 22 + w <= width() - 8)
                    card.moveLeft(box.right() + 22);
                else if (box.left() - 22 - w >= 8)
                    card.moveRight(box.left() - 22);
                else if (box.bottom() + 22 + h <= height() - 8)
                    card.moveTop(box.bottom() + 22);
                else if (box.top() - 22 - h >= 8)
                    card.moveBottom(box.top() - 22);
            }
        }
        auto text = m_ruler
            ? (m_pinned ? "Return copies CSS     ·     Drag again to measure     ·     Esc closes"
                        : "Drag to measure     ·     Space sets a corner     ·     Esc closes")
            : "Click to copy     ·     Tab changes format     ·     Arrows move 1 pixel     ·     Esc closes";
        if (width() < 530)
            text = m_ruler ? (m_pinned ? "Return to copy  ·  Esc to close" : "Drag to measure  ·  Esc to close") : "Click to copy  ·  Tab for format  ·  Esc";
        if (m_tile) {
            if (width() < 530)
                text = m_pinned ? "Return to pin  ·  Esc to close" : "Drag a region  ·  Esc to close";
            else
                text = m_pinned ? "Return pins this area     ·     The tile follows scrolling     ·     Esc closes"
                                : "Drag a region to keep in view     ·     Space sets a corner     ·     Esc closes";
        }
        if (m_source.has_value()) {
            if (width() < 530)
                text = m_pinned ? "Return to read  ·  Esc to close" : "Drag over text  ·  Esc to close";
            else
                text = m_pinned ? "Return reads the selection     ·     Drag again to adjust     ·     Esc closes"
#if defined(AK_OS_MACOS)
                                : "Drag over text     ·     Read on this Mac     ·     Esc closes";
#else
                                : "Drag over text     ·     Read on this computer     ·     Esc closes";
#endif
        }
        auto hint_font = font();
        hint_font.setPixelSize(12);
        hint_font.setWeight(QFont::Medium);
        auto hint_width = qMin(width() - 16, QFontMetrics(hint_font).horizontalAdvance(text) + 32);
        QRect hint((width() - hint_width) / 2, height() - 58, hint_width, 36);
        if (hint.intersects(card) || hint.adjusted(-10, -10, 10, 10).contains(at))
            hint.moveTop(18);
        if (hint.intersects(card) || hint.contains(at))
            hint = {};
        m_guide = QString::fromUtf8(text);

        // A pointer move normally changes just the lens and cursor. Let Qt
        // clip the bitmap blit to the union of their old and new footprints.
        // On a drag the shade also changes, but only inside the two boxes.
        QRegion area = card.adjusted(-6, -6, 6, 8);
        area += QRect(at.x() - 18, at.y() - 18, 37, 37);
        if (!hint.isEmpty())
            area += hint.adjusted(-6, -6, 6, 8);
        bool shade = m_ruler && m_anchor.has_value();
        if (shade) {
            area += QRectF(logical(*m_anchor), logical(m_point)).normalized().toAlignedRect().adjusted(-6, -6, 6, 6);
        }
        m_card = card;
        m_hint = hint;
        if (m_shading != shade)
            update();
        else
            update(area | m_dirty);
        m_shading = shade;
        m_dirty = AK::move(area);
    }

    QPointer<WebContentView> m_view;
    URL::URL m_address;
    pid_t m_pid;
    double m_zoom;
    double m_density;
    bool m_ruler;
    bool m_tile;
    Optional<Watch::Picker> m_watch;
    Optional<JsonObject> m_source;
    bool m_pinned { false };
    bool m_done { false };
    int m_format { 0 };
    QPoint m_point;
    Optional<QPoint> m_anchor;
    Optional<QRgb> m_reference;
    Optional<Gfx::ShareableBitmap> m_snapshot;
    QImage m_frame;
    JsonObject m_readout;
    QRect m_card;
    QRect m_hint;
    QString m_guide;
    QRegion m_dirty;
    bool m_shading { false };
};

}

static void dismiss_inspector(WebContentView& view)
{
    for (auto name : { "epochWatchPicker", "epochInspector" }) {
        if (auto* inspector = view.findChild<QWidget*>(name, Qt::FindDirectChildrenOnly))
            static_cast<Inspector*>(inspector)->dismiss();
    }
}

void TextLens::cancel(WebContentView& view)
{
    dismiss_inspector(view);
    if (auto* dialog = view.findChild<QDialog*>("epochTextLens"))
        dialog->reject();
}

void TextLens::overlay(WebContentView& view, JsonObject source, QRect selection)
{
    auto* host = qobject_cast<BrowserWindow*>(view.window());
    if (!host || !host->current_tab() || &host->view() != &view || !view.isVisible())
        return;
    cancel(view);
    new Inspector(view, *host->current_tab(), "ocr"sv, {}, AK::move(source), selection);
}

void Watch::overlay(WebContentView& view, Picker picker)
{
    auto* host = qobject_cast<BrowserWindow*>(view.window());
    if (!host || !host->current_tab() || &host->view() != &view || !view.isVisible())
        return;
    dismiss_inspector(view);
    new Inspector(view, *host->current_tab(), "watch"sv, AK::move(picker));
}

void show_epoch_inspector(WebContentView& view, StringView tool)
{
    auto* host = qobject_cast<BrowserWindow*>(view.window());
    if (!host || !host->current_tab() || &host->view() != &view || !view.isVisible())
        return;
    if (tool == "screenshot"sv) {
        if (view.on_request_screenshot)
            view.on_request_screenshot();
        return;
    }
    if (tool == "tile"sv) {
        if (view.is_private() == WebView::IsPrivate::Yes || !view.url().scheme().is_one_of("http"sv, "https"sv)
            || view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone))
            return show_epoch_notice(view, "Live tiles are unavailable on this page");
        if (show_existing_epoch_tile(view))
            return;
    }
    if (view.is_loading() || view.width() < 210 || view.height() < 170 || view.url().includes_credentials() || !view.url().scheme().is_one_of("http"sv, "https"sv, "file"sv)) {
        show_epoch_notice(view, "Open a web page at a larger size to use this tool");
        return;
    }
    dismiss_inspector(view);
    new Inspector(view, *host->current_tab(), tool);
}

}
