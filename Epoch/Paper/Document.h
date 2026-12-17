/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Array.h>
#include <Epoch/Epoch.h>
#include <Epoch/Paper/Bounds.h>
#include <UI/Qt/StringUtils.h>

#include <QBuffer>
#include <QFontDatabase>
#include <QImageReader>
#include <QPainter>
#include <QPdfWriter>
#include <QSharedPointer>
#include <QTextLayout>

namespace Ladybird::Paper {

class PdfBuffer final : public QBuffer {
public:
    bool failed { false };

private:
    qint64 writeData(char const* data, qint64 length) override
    {
        if (failed || length < 0 || length > 64 * 1024 * 1024 - pos()) {
            failed = true;
            return -1;
        }
        auto written = QBuffer::writeData(data, length);
        failed = written != length;
        return written;
    }
};

inline QString field(JsonObject const& data, StringView name)
{
    return qstring_from_ak_string(data.get_string(name).value_or(String {}));
}

struct Block {
    QString kind;
    QString text;
    QImage image;
    QList<QTextLayout::FormatRange> styles;
    QList<QTextLayout::FormatRange> marks;
    QSharedPointer<QTextLayout> layout;
    QList<int> heights;
    int inset { 0 };
};

struct Placement {
    int index;
    int first;
    int end;
    int top;
};

// The screen and PDF use the same shaped lines, images and Rust page plan.
// Coordinates are 1/144 inch. Text is painted as text. No HTML interpreter
// or remote image resolver is involved.
class Document {
public:
    QString title;
    QString source;
    QString filename;
    bool web { false };
    bool partial { false };
    bool drawing { false };
    bool has_marks { false };
    int omitted { 0 };
    bool footer { true };

    explicit Document(JsonObject const& data)
        : title(field(data, "title"sv))
        , source(field(data, "source"sv))
        , filename(field(data, "filename"sv))
        , web(data.get_bool("web"sv).value_or(false))
        , partial(data.get_bool("partial"sv).value_or(false))
        , drawing(data.has("drawing"sv))
        , omitted(data.get_integer<int>("omitted"sv).value_or(0))
    {
        if (drawing) {
            image = decode(data, "drawing"sv, "png");
            return;
        }
        auto content = data.get_array("blocks"sv);
        if (!content.has_value() || (web && content->is_empty()))
            return;
        Block heading;
        heading.kind = "title";
        heading.text = title;
        m_blocks.append(move(heading));
        for (auto const& entry : content->values()) {
            if (!entry.is_object())
                continue;
            auto const& row = entry.as_object();
            Block block;
            block.kind = field(row, "kind"sv);
            block.text = field(row, "text"sv);
            if (block.kind == "image") {
                block.image = decode(row, "data"sv, field(row, "type"sv).toLatin1());
                if (block.image.isNull()) {
                    ++omitted;
                    block.kind = "quote";
                    if (block.text.isEmpty())
                        block.text = "Image omitted";
                }
            }
            for (auto key : { "runs"sv, "marks"sv }) {
                auto styles = row.get_array(key);
                if (!styles.has_value())
                    continue;
                for (auto const& run : styles->values()) {
                    if (!run.is_array() || run.as_array().size() < 2)
                        continue;
                    auto const& parts = run.as_array();
                    auto from = parts.at(0).get_integer<int>().value_or(-1);
                    auto length = parts.at(1).get_integer<int>().value_or(-1);
                    if (from < 0 || length <= 0 || length > block.text.size() - from)
                        continue;
                    QTextCharFormat style;
                    if (key == "marks"sv) {
                        style.setBackground(QColor(255, 232, 161));
                        block.marks.append({ from, length, style });
                        has_marks = true;
                    } else if (parts.size() == 3 && parts.at(2).is_string()) {
                        auto kind = parts.at(2).as_string();
                        if (kind == "**"sv)
                            style.setFontWeight(QFont::Bold);
                        else if (kind == "~~"sv)
                            style.setFontStrikeOut(true);
                        else
#if defined(AK_OS_MACOS)
                            style.setFontFamilies({ "Menlo" });
#else
                            style.setFontFamilies({ QFontDatabase::systemFont(QFontDatabase::FixedFont).family() });
#endif
                        block.styles.append({ from, length, style });
                    }
                }
            }
            m_blocks.append(move(block));
        }
    }

    bool has_text() const { return !m_blocks.is_empty(); }
    int count() const { return m_raster ? m_slices.size() : m_pages.size(); }
    QSize size() const { return m_size; }
    QImage image;

    bool layout(bool from_image, bool letter, bool landscape, int font_size, bool highlights)
    {
        m_raster = from_image;
        m_pages.clear();
        m_slices.clear();
        m_paper = QPageSize(letter ? QPageSize::Letter : QPageSize::A4);
        m_landscape = landscape;
        m_size = m_paper.sizePixels(144);
        if (landscape)
            m_size.transpose();
        int horizontal = m_raster ? 64 : 105;
        int top = footer ? 110 : m_raster ? 64 : 90;
        m_body = QRect(QPoint(), m_size).adjusted(horizontal, top, -horizontal, -top);
        if (m_raster)
            return slice();
        if (!has_text())
            return false;
        JsonArray blocks;
        size_t lines = 0;
        for (auto& block : m_blocks) {
            if (!shape(block, font_size, highlights))
                return false;
            lines += block.heights.size();
            if (lines > 30000)
                return false;
            JsonArray heights;
            for (auto value : block.heights)
                heights.must_append(value);
            JsonObject item;
            item.set("kind"sv, ak_string_from_qstring(block.kind));
            item.set("heights"sv, move(heights));
            blocks.must_append(move(item));
        }
        JsonObject query;
        query.set("height"sv, m_body.height());
        query.set("blocks"sv, move(blocks));
        auto plan = Epoch::answer("paper:layout"sv, move(query));
        if (!plan.has_value() || !plan->is_object())
            return false;
        auto pages = plan->as_object().get_array("pages"sv);
        if (!pages.has_value() || pages->is_empty())
            return false;
        for (auto const& page : pages->values()) {
            if (!page.is_array())
                return false;
            QList<Placement> placements;
            for (auto const& span : page.as_array().values()) {
                if (!span.is_array() || span.as_array().size() != 4)
                    return false;
                auto part = [&](size_t i) { return span.as_array().at(i).get_integer<int>().value_or(-1); };
                Placement loc { part(0), part(1), part(2), part(3) };
                if (loc.index < 0 || static_cast<size_t>(loc.index) >= m_blocks.size()
                    || loc.first < 0 || loc.first >= loc.end || loc.end > m_blocks[loc.index].heights.size()
                    || loc.top < 0 || loc.top >= m_body.height())
                    return false;
                placements.append(loc);
            }
            m_pages.append(move(placements));
        }
        return count() > 0;
    }

    void paint(QPainter& painter, int page) const
    {
        painter.save();
        painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
        painter.fillRect(QRect(QPoint(), m_size), Qt::white);
        if (footer)
            paint_chrome(painter, page);
        if (m_raster) {
            auto rect = m_slices[page];
            auto target = rect.size().scaled(m_body.size(), Qt::KeepAspectRatio);
            auto position = m_body.topLeft();
            if (drawing)
                position += QPoint((m_body.width() - target.width()) / 2, (m_body.height() - target.height()) / 2);
            painter.drawImage(QRect(position, target), image, rect);
        } else {
            painter.translate(m_body.topLeft());
            for (auto const& span : m_pages[page]) {
                auto const& b = m_blocks[span.index];
                auto y = span.top;
                if (!b.image.isNull()) {
                    auto sz = image_size(b.image);
                    painter.drawImage(QRect(QPoint((m_body.width() - sz.width()) / 2, y), sz), b.image);
                    continue;
                }
                auto quote = b.kind == "quote";
                auto code = b.kind == "code";
                int height = 0;
                for (auto i = span.first; i < span.end; ++i)
                    height += b.heights[i];
                if (quote)
                    painter.fillRect(1, y + 1, 5, height - 3, QColor(53, 134, 117));
                if (code)
                    painter.fillRect(0, y, m_body.width(), height, QColor(241, 244, 246));
                painter.setPen(quote ? QColor(42, 87, 83) : QColor(29, 39, 49));
                for (int i = span.first; i < span.end; ++i) {
                    auto line = b.layout->lineAt(i);
                    auto offset = (b.heights[i] - line.height()) / 2.0;
                    line.draw(&painter, QPointF(b.inset, y + offset));
                    y += b.heights[i];
                }
            }
        }
        painter.restore();
    }

    QByteArray pdf() const
    {
        if (!count())
            return {};
        PdfBuffer buffer;
        if (!buffer.open(QIODevice::WriteOnly))
            return {};
        {
            QPdfWriter writer(&buffer);
            writer.setResolution(144);
            writer.setCreator("Epoch Next");
            writer.setTitle(title);
            writer.setAuthor(QString());
            writer.setPageLayout(QPageLayout(m_paper, m_landscape ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF(), QPageLayout::Point));
            QPainter painter;
            if (!painter.begin(&writer))
                return {};
            for (int i = 0; i < count(); ++i) {
                if (buffer.failed || (i && !writer.newPage()))
                    return {};
                paint(painter, i);
            }
            if (!painter.end())
                return {};
        }
        return buffer.failed ? QByteArray {} : buffer.data();
    }

private:
    QImage decode(JsonObject const& row, StringView key, QByteArray type)
    {
        auto value = row.get_string(key);
        if (!value.has_value() || type.isEmpty())
            return {};
        auto bytes = value->bytes_as_string_view();
        auto binary = QByteArray::fromBase64(QByteArray::fromRawData(bytes.characters_without_null_termination(), bytes.length()), QByteArray::AbortOnBase64DecodingErrors);
        QBuffer source_buffer(&binary);
        source_buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&source_buffer, type);
        reader.setAutoDetectImageFormat(false);
        reader.setAutoTransform(true);
        auto pixels = reader.size();
        if (!Epoch::Paper::valid_size({ pixels.width(), pixels.height() }))
            return {};
        auto count = pixels.width() * pixels.height();
        if (count > m_budget)
            return {};
        m_budget -= count;
        return reader.read();
    }

    QSize image_size(QImage const& source_image) const
    {
        return source_image.size().scaled(m_body.width(), m_body.height() * 3 / 5, Qt::KeepAspectRatio);
    }

    bool slice()
    {
        if (image.isNull())
            return false;
        if (drawing) {
            m_slices.append(image.rect());
            return true;
        }
        auto rows = static_cast<size_t>(m_body.height()) * image.width() / m_body.width();
        Array<u32, 200> cuts {};
        ReadonlyBytes pixels { image.constBits(), static_cast<size_t>(image.sizeInBytes()) };
        auto used = Epoch::page_cuts(pixels, image.width(), image.height(), image.bytesPerLine(), rows, cuts.span());
        int top = 0;
        for (size_t i = 0; i < used; ++i) {
            auto y = static_cast<int>(cuts[i]);
            m_slices.append(QRect(0, top, image.width(), y - top));
            top = y;
        }
        return top == image.height() && used;
    }

    bool shape(Block& block, int font_size, bool highlights)
    {
        block.heights.clear();
        if (!block.image.isNull()) {
            block.heights.append(image_size(block.image).height());
            return block.heights.last() > 0;
        }
        auto heading = block.kind == "heading";
        auto title_line = block.kind == "title";
        auto code = block.kind == "code";
        auto quote = block.kind == "quote";
        block.inset = quote ? 30 : code ? 16 : 0;
        QFont face = code ? QFontDatabase::systemFont(QFontDatabase::FixedFont)
                          : heading ? QFontDatabase::systemFont(QFontDatabase::GeneralFont) : QFont("Georgia");
        auto scale = title_line ? 1.94 : heading ? 1.18 : code ? 0.88 : 1.0;
        face.setPixelSize(qRound(scale * font_size));
        face.setBold(heading);
        face.setItalic(quote);
        auto text = block.text.isEmpty() ? QStringLiteral(" ") : block.text;
        if (text.size() > 256 * 1024)
            return false;
        text.replace(QChar::LineFeed, QChar::LineSeparator);
        block.layout = QSharedPointer<QTextLayout>::create(text, face);
        QTextOption options;
        options.setUseDesignMetrics(true);
        options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        block.layout->setTextOption(options);
        block.layout->setFormats(highlights ? block.styles + block.marks : block.styles);
        block.layout->setCacheEnabled(true);
        block.layout->beginLayout();
        while (true) {
            auto line = block.layout->createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(m_body.width() - 2 * block.inset);
            line.setPosition(QPointF(0, 0));
            block.heights.append(qCeil(line.height() * (heading || title_line ? 1.08 : 1.28)));
            if (block.heights.size() > 30000)
                break;
        }
        block.layout->endLayout();
        return !block.heights.isEmpty() && block.heights.size() <= 30000;
    }

    void paint_chrome(QPainter& painter, int index) const
    {
        auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
        font.setPixelSize(17);
        font.setWeight(QFont::Medium);
        painter.setFont(font);
        auto x = m_body.x();
        auto right = m_body.right();
        painter.setPen(QColor(193, 205, 207));
        painter.drawLine(x, 78, right, 78);
        painter.drawLine(x, m_size.height() - 77, right, m_size.height() - 77);
        auto metrics = QFontMetrics(font);
        painter.setPen(QColor(32, 90, 81));
        painter.drawText(x, 58, metrics.elidedText(source, Qt::ElideRight, m_body.width()));
        painter.setPen(QColor(76, 89, 98));
        auto number = QString("%1  /  %2").arg(index + 1).arg(count());
        painter.drawText(x, m_size.height() - 43, metrics.elidedText(title, Qt::ElideRight, m_body.width() - 130));
        painter.drawText(right - metrics.horizontalAdvance(number), m_size.height() - 43, number);
    }

    Vector<Block> m_blocks;
    QList<QList<Placement>> m_pages;
    QList<QRect> m_slices;
    QPageSize m_paper;
    QRect m_body;
    QSize m_size;
    bool m_landscape { false };
    bool m_raster { false };
    int m_budget { 24 * 1024 * 1024 };
};

}
