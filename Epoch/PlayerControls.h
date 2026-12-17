/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/Theme.h>

#include <QAbstractButton>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QStyle>

namespace Ladybird::PlayerUI {

class Line final : public QLabel {
public:
    Line(int pixels, QFont::Weight weight, QWidget* parent = nullptr)
        : QLabel(parent)
    {
        setTextFormat(Qt::PlainText);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setMinimumWidth(0);
        auto font = this->font();
        font.setPixelSize(pixels);
        font.setWeight(weight);
        setFont(font);
        setFixedHeight(fontMetrics().height() + 2);
    }

    void display(QString const& text)
    {
        if (m_full == text)
            return;
        m_full = text;
        setAccessibleName(m_full);
        setToolTip(m_full.toHtmlEscaped());
        fit();
    }

private:
    void resizeEvent(QResizeEvent* event) override
    {
        QLabel::resizeEvent(event);
        fit();
    }
    void fit()
    {
        auto label = fontMetrics().elidedText(m_full, Qt::ElideRight, width());
        if (label != text())
            setText(label);
    }
    QString m_full;
};

// The cover stays local. A site's artwork URL is never requested here.
class Sleeve final : public QWidget {
public:
    explicit Sleeve(int side)
    {
        setFixedSize(side, side);
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(width() / 64., height() / 64.);
        QPainterPath edge;
        edge.addRoundedRect(QRectF(0, 0, 64, 64), 11, 11);
        p.setClipPath(edge);
        QLinearGradient paper(0, 0, 45, 70);
        paper.setColorAt(0., QColor("#ffd27c"));
        paper.setColorAt(.55, QColor("#f47b3f"));
        paper.setColorAt(1., QColor("#c83d27"));
        p.fillPath(edge, paper);
        p.translate(36, 37);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#30262a"));
        p.drawEllipse(QPointF(), 29, 29);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#5a4946"), .95));
        for (auto r : { 15, 17, 21, 23, 26 })
            p.drawEllipse(QPointF(), r, r);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#ffaf58"));
        p.drawEllipse(QPointF(), 11, 11);
        p.setBrush(QColor("#f86632"));
        p.drawEllipse(QPointF(), 7, 7);
        p.setBrush(QColor("#31252a"));
        p.drawEllipse(QPointF(), 2.4, 2.4);
        p.setPen(QPen(QColor("#fff2bd"), 1.7, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(-23, -23, 46, 46), 104 * 16, 36 * 16);
        p.drawArc(QRectF(-18, -18, 36, 36), 115 * 16, 35 * 16);
    }
};

enum class Symbol {
    Play,
    Pause,
    Previous,
    Next,
    Rewind,
    Forward,
    Choose,
    Visualize,
    Captions,
    Visit,
    Expand,
    Sound,
    Silent,
};

class Button final : public QAbstractButton {
public:
    Button(Symbol symbol, QString const& name, QString const& hint, int size)
        : m_symbol(symbol)
    {
        setFixedSize(size, size);
        setObjectName(name);
        setFocusPolicy(Qt::StrongFocus);
        setAccessibleName(hint);
        setToolTip(hint);
        setCursor(Qt::PointingHandCursor);
    }

    void change(Symbol icon, QString const& hint)
    {
        if (icon == m_symbol && hint == accessibleName())
            return;
        m_symbol = icon;
        setAccessibleName(hint);
        setToolTip(hint);
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        auto const& palette = Theme::chrome(*this);
        bool main = m_symbol == Symbol::Play || m_symbol == Symbol::Pause;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        auto accent = Theme::accent_fill();
        auto ink = main ? QColor(Qt::white) : palette.text;
        if (!isEnabled())
            p.setOpacity(.38);
        p.setBrush(main                      ? (isDown() ? accent.darker(110) : underMouse() ? accent.lighter(112)
                                                                                             : accent)
                : (isDown() || underMouse()) ? palette.hover
                                             : QColor(Qt::transparent));
        p.setPen(hasFocus() ? QPen(Theme::accent(), 1.) : QPen(Qt::NoPen));
        p.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
        p.setPen(QPen(ink, 1.55, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.translate(width() / 2., height() / 2.);
        if (width() < 27)
            p.scale(.85, .85);
        auto triangle = [&](qreal left) {
            p.setBrush(ink);
            p.drawPolygon(QPolygonF { { left, -6.5 }, { left + 10., 0. }, { left, 6.5 } });
        };
        switch (m_symbol) {
        case Symbol::Play:
            triangle(-3.8);
            break;
        case Symbol::Pause:
            p.fillRect(QRectF(-5.1, -6.8, 3.65, 13.6), ink);
            p.fillRect(QRectF(1.45, -6.8, 3.65, 13.6), ink);
            break;
        case Symbol::Previous:
        case Symbol::Next:
            if (m_symbol == Symbol::Previous)
                p.scale(-1, 1);
            p.scale(.87, .87);
            triangle(-6.5);
            p.drawLine(7, -7, 7, 7);
            break;
        case Symbol::Rewind:
        case Symbol::Forward: {
            p.save();
            if (m_symbol == Symbol::Rewind)
                p.scale(-1, 1);
            p.drawArc(QRectF(-8.5, -8., 17., 17.), 90 * 16, 305 * 16);
            p.drawPolyline(QPolygonF { { -1.8, -10.7 }, { 1.1, -8. }, { -1.8, -5.3 } });
            p.restore();
            auto font = p.font();
            font.setPixelSize(8);
            font.setWeight(QFont::Bold);
            p.setFont(font);
            p.drawText(QRectF(-8, -6, 16, 14), Qt::AlignCenter, "10");
            break;
        }
        case Symbol::Choose:
            p.drawPolyline(QPolygonF { { -5., -2. }, { 0., 3. }, { 5., -2. } });
            break;
        case Symbol::Visualize:
            for (int i = -2; i <= 2; ++i) {
                auto height = i == 0 ? 8 : qAbs(i) == 1 ? 5 : 2;
                p.drawLine(i * 4, -height, i * 4, height);
            }
            break;
        case Symbol::Captions:
            p.drawRoundedRect(QRectF(-9., -6.5, 18., 13.), 3, 3);
            p.drawArc(QRectF(-5.4, -2.7, 4.5, 5.4), 55 * 16, 250 * 16);
            p.drawArc(QRectF(.9, -2.7, 4.5, 5.4), 55 * 16, 250 * 16);
            break;
        case Symbol::Visit:
            p.drawLine(-6, 6, 6, -6);
            p.drawLine(-2, -6, 6, -6);
            p.drawLine(6, -6, 6, 2);
            break;
        case Symbol::Expand:
            p.drawRoundedRect(QRectF(-8., -6., 16., 12.), 2, 2);
            p.fillRect(QRectF(0, 0, 6, 4), ink);
            break;
        case Symbol::Sound:
        case Symbol::Silent:
            p.drawPolygon(QPolygonF { { -8., -2. }, { -5., -2. }, { 0., -6. }, { 0., 6. }, { -5., 2. }, { -8., 2. } });
            if (m_symbol == Symbol::Sound) {
                for (auto r : { 4., 7.5 })
                    p.drawArc(QRectF(-r, -r, 2 * r, 2 * r), -40 * 16, 80 * 16);
            } else {
                p.drawLine(4, -2, 8, 2);
                p.drawLine(4, 2, 8, -2);
            }
            break;
        }
    }

    Symbol m_symbol;
};

class SeekBar final : public QSlider {
public:
    SeekBar()
        : QSlider(Qt::Horizontal)
    {
        setObjectName("epochPlayerPosition");
        setAccessibleName("Playback position");
        setMinimumWidth(25);
        setMinimumHeight(18);
        setTracking(false);
        setSingleStep(5000);
        setPageStep(10000);
    }

private:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton)
            return QSlider::mousePressEvent(event);
        setSliderDown(true);
        move_to(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (isSliderDown())
            move_to(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && isSliderDown()) {
            move_to(event);
            setSliderDown(false);
        }
    }
    void move_to(QMouseEvent* event)
    {
        auto position = QStyle::sliderValueFromPosition(minimum(), maximum(), event->position().toPoint().x() - 6, qMax(1, width() - 12), layoutDirection() == Qt::RightToLeft);
        setSliderPosition(position);
    }
};

}
