/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/Icon.h>
#include <QComboBox>
#include <QPainter>
#include <QStyleOptionComboBox>

namespace Ladybird {

class EpochChoice final : public QComboBox {
public:
    using QComboBox::QComboBox;
    void set_chevron_color(QColor const& ink) { m_ink = ink; }

private:
    QColor m_ink;
    void paintEvent(QPaintEvent* event) override
    {
        QComboBox::paintEvent(event);
        // The themed field removes the system dropdown indicator.
        QStyleOptionComboBox option;
        initStyleOption(&option);
        auto arrow = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        QPainter painter(this);
        auto icon = m_ink.isValid() ? create_chrome_icon(ChromeIcon::ChevronDown, m_ink) : create_chrome_icon(ChromeIcon::ChevronDown, palette());
        icon.paint(&painter, arrow, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }
};

}
