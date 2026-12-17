/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QTabBar>

namespace Epoch {

// Qt lays out visible horizontal tabs for us. Ladybird draws vertical tabs
// itself. Map rows in both directions once per fold, outside the paint loop.
class TabRows {
public:
    void rebuild(QTabBar const& bar)
    {
        m_indices.clear();
        m_rows.clear();
        for (int i = 0; i < bar.count(); ++i) {
            if (!bar.isTabVisible(i)) {
                m_rows.append(-1);
                continue;
            }
            m_rows.append(static_cast<int>(m_indices.size()));
            m_indices.append(i);
        }
        if (m_indices.size() == m_rows.size()) {
            m_indices.clear();
            m_rows.clear();
        }
    }

    int count(int total) const { return total == m_rows.size() ? static_cast<int>(m_indices.size()) : total; }
    int row(int index, int total) const { return total == m_rows.size() ? m_rows.value(index, -1) : index; }
    int tab(int row, int total) const { return total == m_rows.size() ? m_indices.value(row, -1) : row; }
    int last(int total) const { return tab(count(total) - 1, total); }

    // Qt can retain an internal scroll offset when setTabVisible() folds
    // neighbours. Ladybird owns the scroll position for its custom painter.
    QRect rect(QTabBar const& bar, int index) const
    {
        auto raw = bar.tabRect(index);
        if (!raw.isValid() || bar.isRightToLeft())
            return raw;
        auto start = bar.tabRect(tab(0, bar.count())).left();
        return raw.translated(-qMin(start, 0), 0);
    }

    int hit(QTabBar const& bar, QPoint point) const
    {
        if (bar.isRightToLeft() || !bar.count() || bar.tabRect(tab(0, bar.count())).left() >= 0)
            return bar.tabAt(point);
        int left = 0;
        int right = count(bar.count());
        while (left < right) {
            auto mid = left + (right - left) / 2;
            auto index = tab(mid, bar.count());
            auto bounds = rect(bar, index);
            if (point.x() < bounds.left())
                right = mid;
            else if (point.x() > bounds.right())
                left = mid + 1;
            else
                return bounds.contains(point) ? index : -1;
        }
        return -1;
    }

private:
    QList<int> m_indices;
    QList<int> m_rows;
};

}
