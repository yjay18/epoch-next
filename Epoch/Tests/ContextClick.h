/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "WindowWait.h"
#include <QElapsedTimer>
#include <QMenu>

namespace Ladybird::WindowTest {

inline QAction* visible_action(QMenu& menu, QString const& label)
{
    for (auto* action : menu.actions()) {
        if (action->isVisible() && action->text() == label)
            return action;
    }
    return nullptr;
}

// Run the real popup path including the WebContent hit test. On macOS
// right-clicking a word can change the selection before the menu opens.
inline void context_click(QWidget& view, QPointF point, QString const& name, Function<bool(QMenu&)> ready = {})
{
    VERIFY(QGuiApplication::platformName() == "offscreen");
    auto global = view.mapToGlobal(point);
    QTimer poll;
    QElapsedTimer opened;
    opened.start();
    bool sent = false;
    QObject::connect(&poll, &QTimer::timeout, &view, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        auto* action = visible_action(*menu, name);
        if (!action || !action->isEnabled() || (ready && !ready(*menu))) {
            if (opened.elapsed() > 2700) {
                for (auto* item : menu->actions())
                    dbgln("Context item {} visible {} enabled {}", item->text().toStdString().c_str(), item->isVisible(), item->isEnabled());
                poll.stop();
                menu->close();
            }
            return;
        }
        poll.stop();
        menu->close();
        action->trigger();
        sent = true;
    });
    poll.start(20);
    QMouseEvent down(QEvent::MouseButtonPress, point, global, Qt::RightButton, Qt::RightButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, point, global, Qt::RightButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &down);
    QApplication::sendEvent(&view, &up);
    until("native context menu"sv, [&] { return sent || !poll.isActive(); }, 5200);
    VERIFY(sent);
}

}
