/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <UI/Qt/Icon.h>
#include <QComboBox>
#include <QPainter>
#include <QStyleOptionComboBox>

namespace Ladybird {

class DotChoice final : public QComboBox {
public:
    using QComboBox::QComboBox;

private:
    void paintEvent(QPaintEvent* event) override
    {
        QComboBox::paintEvent(event);
        // The themed field removes the system dropdown indicator.
        QStyleOptionComboBox option;
        initStyleOption(&option);
        auto arrow = style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxArrow, this);
        QPainter painter(this);
        create_chrome_icon(ChromeIcon::ChevronDown, palette()).paint(&painter, arrow, Qt::AlignCenter, isEnabled() ? QIcon::Normal : QIcon::Disabled);
    }
};

}
