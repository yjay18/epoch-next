/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <UI/Qt/StringUtils.h>

#include <QDateTime>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTextLayout>
#include <QUrl>

namespace Ladybird::Recall {

enum Role {
    Kind = Qt::UserRole,
    Identifier,
    Address,
    Detail,
    Timestamp,
    TitleRanges,
    DetailRanges,
};

struct Category {
    char const* id;
    char const* label;
    char const* tag;
};

constexpr Category categories[] = {
    { "tab", "Open tabs", "TAB" },
    { "note", "Notes", "NOTE" },
    { "reading", "Reading list", "READER" },
    { "drawing", "Drawings", "DRAW" },
    { "space", "Spaces", "SPACE" },
    { "chat", "Chats", "CHAT" },
    { "page", "Archived pages", "PAGE" },
    { "history", "Recent history", "HISTORY" },
};

inline QString string_field(JsonObject const& data, StringView field)
{
    return qstring_from_ak_string(data.get_string(field).value_or(String {}));
}

inline QVariantList ranges(JsonObject const& data, StringView field)
{
    QVariantList list;
    if (auto spans = data.get_array(field); spans.has_value()) {
        for (auto const& span : spans->values()) {
            if (span.is_array() && span.as_array().size() == 2) {
                auto from = span.as_array()[0].get_integer<int>().value_or(-1);
                auto size = span.as_array()[1].get_integer<int>().value_or(0);
                if (from >= 0 && size > 0)
                    list.append(QPoint(from, size));
            }
        }
    }
    return list;
}

inline void append_row(QListWidget& rows, JsonObject const& data)
{
    auto* row = new QListWidgetItem(string_field(data, "title"sv), &rows);
    row->setData(Kind, string_field(data, "kind"sv));
    row->setData(Identifier, string_field(data, "id"sv));
    row->setData(Address, string_field(data, "url"sv));
    auto snippet = string_field(data, "snippet"sv);
    row->setData(Detail, snippet);
    row->setData(TitleRanges, ranges(data, "titleMarks"sv));
    row->setData(DetailRanges, ranges(data, "marks"sv));
    if (auto at = data.get_integer<i64>("at"sv); at.has_value() && *at > 0) {
        auto date = QDateTime::fromMSecsSinceEpoch(*at).date();
        auto today = QDate::currentDate();
        row->setData(Timestamp, date == today ? QString("Today") : date.toString(date.year() == today.year() ? "d MMM" : "d MMM yy"));
    }
    // Never auto-detect rich text in page titles, excerpts or tooltips.
    row->setData(Qt::AccessibleDescriptionRole, snippet);
}

class ResultDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return { 290, 66 }; }

    void paint(QPainter* painter, QStyleOptionViewItem const& style, QModelIndex const& row) const override
    {
        painter->save();
        painter->setClipRect(style.rect);
        painter->setRenderHint(QPainter::Antialiasing);
        bool selected = style.state & QStyle::State_Selected;
        QColor accent(style.palette.base().color().lightness() > 128 ? "#b34419" : "#ff9966");
        auto text = style.palette.text().color();
        auto muted = text;
        muted.setAlpha(170);
        auto rect = style.rect.adjusted(0, 2, 0, -2);
        if (selected || (style.state & QStyle::State_MouseOver)) {
            auto tint = selected ? accent : text;
            tint.setAlpha(selected ? 25 : 12);
            painter->setPen(Qt::NoPen);
            painter->setBrush(tint);
            painter->drawRoundedRect(rect, 9, 9);
        }

        auto font = style.font;
        font.setPixelSize(10);
        font.setWeight(QFont::Bold);
        font.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        painter->setFont(font);
        painter->setPen(selected ? accent : muted);
        if (row.data(Kind).toString() == "bookmarks")
            painter->drawText(rect.adjusted(13, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, "SAVED");
        for (auto const& category : categories) {
            if (row.data(Kind).toString() == category.id) {
                painter->drawText(rect.adjusted(13, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, category.tag);
                break;
            }
        }
        font = style.font;
        font.setPixelSize(12);
        painter->setFont(font);
        painter->setPen(muted);
        painter->drawText(rect.adjusted(0, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, row.data(Timestamp).toString());
        int right = 18 + (row.data(Timestamp).toString().isEmpty() ? 0 : 66);
        auto line = [&](int role, int ranges_role, int y, bool title) {
            auto face = style.font;
            face.setPixelSize(title ? 15 : 13);
            if (title)
                face.setWeight(QFont::DemiBold);
            int width = rect.width() - 82 - right;
            auto visible = QFontMetrics(face).elidedText(row.data(role).toString(), Qt::ElideRight, width);
            QTextLayout layout(visible, face);
            QList<QTextLayout::FormatRange> matches;
            for (auto const& range : row.data(ranges_role).toList()) {
                auto span = range.toPoint();
                if (span.x() >= visible.size())
                    continue;
                QTextCharFormat format;
                format.setForeground(accent);
                format.setFontWeight(QFont::Bold);
                matches.append({ span.x(), span.y(), format });
            }
            layout.setFormats(matches);
            layout.beginLayout();
            auto first = layout.createLine();
            if (first.isValid())
                first.setLineWidth(width);
            layout.endLayout();
            painter->save();
            painter->setClipRect(rect.adjusted(82, 0, -right, 0), Qt::IntersectClip);
            painter->setPen(title ? text : muted);
            layout.draw(painter, rect.topLeft() + QPoint(82, y));
            painter->restore();
        };
        bool detail = !row.data(Detail).toString().isEmpty();
        line(Qt::DisplayRole, TitleRanges, detail ? 10 : 21, true);
        if (detail)
            line(Detail, DetailRanges, 34, false);
        painter->restore();
    }
};

}
