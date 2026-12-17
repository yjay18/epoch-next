/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <QPainter>
#include <QPainterPath>
#include <QWidget>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>
#include <cmath>

namespace Ladybird::Performance {

inline QString text(JsonObject const& data, StringView key)
{
    return qstring_from_ak_string(data.get_string(key).value_or(String {}));
}

// Paint only on a fresh measurement, exposure or resize. The arcs and small
// multiples below use the same normalized samples as the accessible summary.
class Gauges final : public QWidget {
public:
    explicit Gauges(QWidget* parent)
        : QWidget(parent)
    {
        setObjectName("epochGauges");
        setFixedHeight(290);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

    void update_reading(JsonObject frame)
    {
        m_frame = AK::move(frame);
        QString description = QString("Memory %1. CPU %2.").arg(text(m_frame, "memory"sv), text(m_frame, "cpu"sv));
        if (auto buckets = m_frame.get_array("buckets"sv); buckets.has_value()) {
            for (auto const& bucket : buckets->values()) {
                auto const& row = bucket.as_object();
                description += QString(" %1 %2, CPU %3.").arg(text(row, "name"sv), text(row, "memory"sv), text(row, "cpu"sv));
            }
        }
        setAccessibleName(description);
        update();
    }

private:
    static void font(QPainter& p, int px, QFont::Weight weight = QFont::Normal)
    {
        auto f = p.font();
        f.setWeight(weight);
        f.setPixelSize(px);
        f.setLetterSpacing(QFont::AbsoluteSpacing, px >= 20 ? -.7 : 0);
        p.setFont(f);
    }

    void dial(QPainter& p, double x, int axis, QString heading, QString value, QString scale, double fraction, QColor ink)
    {
        p.save();
        p.translate(x, 115);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 51; ++i) {
            double angle = (145.0 + 250.0 * i / 50) * 3.141592653589793 / 180;
            double dx = std::cos(angle), dy = std::sin(angle);
            bool lit = i < fraction * 51;
            for (int band = 0; band < 4; ++band) {
                double radius = 76.0 + 5.5 * band;
                QColor color = lit ? ink : QColor("#94a6ad");
                color.setAlphaF(lit ? .48f + .17f * band : .15f + .028f * band);
                p.setBrush(color);
                p.drawEllipse(QPointF(dx * radius, dy * radius), 1.8, 1.8);
            }
            if (i % 5 == 0) {
                p.setPen(QPen(QColor("#82929a"), 1));
                p.drawLine(QPointF(dx * 100, dy * 100), QPointF(dx * 104, dy * 104));
                p.setPen(Qt::NoPen);
            }
        }
        font(p, 14, QFont::DemiBold);
        p.setPen(ink);
        p.drawText(QRectF(-99, -49, 198, 22), Qt::AlignCenter, heading);
        font(p, value.size() > 8 ? 24 : 28, QFont::DemiBold);
        p.setPen(QColor("#f8f6f1"));
        p.drawText(QRectF(-94, -25, 188, 38), Qt::AlignCenter, value);
        font(p, 12);
        p.setPen(QColor("#c1cdd1"));
        p.drawText(QRectF(-101, 16, 202, 20), Qt::AlignCenter, scale);
        p.setPen(QPen(QColor("#314147"), 1));
        p.drawLine(QPointF(-79, 65), QPointF(79, 65));
        if (auto points = m_frame.get_array("history"sv); points.has_value()) {
            QPainterPath line;
            for (size_t i = 0; i < points->size(); ++i) {
                auto v = points->at(i).as_array().at(axis).get_double_with_precision_loss().value_or(0);
                QPointF point(79 - (points->size() - 1 - i) * (158.0 / 29.0), 64.0 - 20 * v);
                if (!i)
                    line.moveTo(point);
                else
                    line.lineTo(point);
            }
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap));
            p.drawPath(line);
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            p.drawEllipse(line.currentPosition(), 2.7, 2.7);
        }
        p.restore();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF panel(0, 0, width(), 195);
        QLinearGradient bg(panel.topLeft(), panel.bottomRight());
        bg.setColorAt(0, QColor("#172729"));
        bg.setColorAt(1, QColor("#10191f"));
        p.setBrush(bg);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(panel, 15, 15);
        p.setPen(QPen(QColor("#324349"), 1));
        p.drawLine(QPointF(width() / 2., 23), QPointF(width() / 2., 174));
        dial(p, width() * .25, 0, "Memory", text(m_frame, "memory"sv), text(m_frame, "scale"sv),
            m_frame.get_double_with_precision_loss("memoryRatio"sv).value_or(0), m_frame.get_bool("over"sv).value_or(false) ? QColor("#ff946a") : QColor("#ffca85"));
        dial(p, width() * .75, 1, "CPU", text(m_frame, "cpu"sv), "100% = one core",
            m_frame.get_double_with_precision_loss("cpuRatio"sv).value_or(0), QColor("#74e2c6"));

        auto buckets = m_frame.get_array("buckets"sv);
        if (!buckets.has_value() || !buckets->size())
            return;
        auto theme = Theme::panel();
        double cell = static_cast<double>(width()) / buckets->size();
        QColor swatches[] { QColor("#dc9054"), QColor("#479580"), QColor("#7c95ca"), QColor("#b086bd"), QColor("#c7ae70") };
        // Rank order comes from Rust. Each amount and name share a column.
        double start = 0;
        for (size_t i = 0; i < buckets->size() && i < 5; ++i) {
            auto const& bucket = buckets->at(i).as_object();
            auto fraction = bucket.get_double_with_precision_loss("ratio"sv).value_or(0);
            auto ink = swatches[i];
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
            if (fraction * width() > 1)
                p.drawRoundedRect(QRectF(start, 211, fraction * width() - 1, 7), 2, 2);
            start += fraction * width();
            double left = cell * i;
            p.drawEllipse(QPointF(left + 4, 239), 3.5, 3.5);
            font(p, 12, QFont::Medium);
            p.setPen(theme.muted);
            p.drawText(QRectF(left + 13, 228, cell - 13, 21), Qt::AlignLeft | Qt::AlignVCenter, text(bucket, "name"sv));
            font(p, 15, QFont::DemiBold);
            p.setPen(theme.text);
            p.drawText(QRectF(left, 249, cell, 22), Qt::AlignLeft | Qt::AlignVCenter, text(bucket, "memory"sv));
        }
    }

    JsonObject m_frame;
};

}
