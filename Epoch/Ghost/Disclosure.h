/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/Theme.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextEdit>

namespace Ladybird::Ghost {

// Typeset the actual wire text. Nothing from a page is treated as markup.
// Keep the original JSON available beside this view for direct inspection.
inline bool show_disclosure(QTextEdit& editor, QString const& body)
{
    auto data = QJsonDocument::fromJson(body.toUtf8()).object();
    if (data.isEmpty())
        return false;
    auto const& colors = Theme::panel();
    editor.clear();
    auto cursor = editor.textCursor();
    auto line = [&](QString const& text, int size, int weight, QColor color, int space) {
        QTextBlockFormat block;
        block.setTopMargin(space);
        block.setLineHeight(118, QTextBlockFormat::ProportionalHeight);
        if (!cursor.atStart())
            cursor.insertBlock(block);
        QTextCharFormat style;
        style.setProperty(QTextFormat::FontPixelSize, size);
        style.setFontWeight(weight);
        style.setForeground(color);
        cursor.insertText(text, style);
    };
    line(data["title"].toString(), 18, 650, colors.text, 0);
    line(data["url"].toString(), 12, 400, colors.muted, 4);
    auto text = data["text"].toString();
    if (!text.isEmpty()) {
        line("PAGE EXCERPTS", 11, 650, colors.link, 18);
        line(text, 14, 400, colors.text, 6);
    }
    auto controls = data["controls"].toArray();
    if (!controls.isEmpty()) {
        line("PAGE CONTROLS", 11, 650, colors.link, 18);
        for (auto const& entry : controls) {
            auto control = entry.toObject();
            auto kind = control["kind"].toString();
            if (!kind.isEmpty())
                kind[0] = kind[0].toUpper();
            line(kind + "    ·    " + control["label"].toString(), 13, 450, colors.body, 6);
        }
    }
    if (data["moreControls"].toBool())
        line("Additional controls omitted", 12, 400, colors.muted, 8);
    editor.moveCursor(QTextCursor::Start);
    return true;
}

}
