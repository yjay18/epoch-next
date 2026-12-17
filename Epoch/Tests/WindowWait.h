/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/EventLoop.h>
#include <QApplication>
#include <QMouseEvent>
#include <QTimer>
#include <QWidget>

namespace Ladybird::WindowTest {

inline void settle(int ms)
{
    bool done = false;
    QTimer::singleShot(ms, [&] { done = true; });
    Core::EventLoop::current().spin_until([&] { return done; });
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

inline void until(StringView stage, auto condition, int ms = 8000)
{
    QTimer wake;
    wake.start(20);
    QTimer limit;
    limit.setSingleShot(true);
    limit.start(ms);
    Core::EventLoop::current().spin_until([&] { return condition() || !limit.isActive(); });
    if (!condition())
        warnln("Timed out waiting for {}", stage);
    VERIFY(condition());
}

inline void click(QWidget& widget, QPointF at)
{
    QMouseEvent down(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&widget, &down);
    QApplication::sendEvent(&widget, &up);
}

inline void capture(QWidget& widget, QString const& name)
{
    VERIFY(QGuiApplication::platformName() == "offscreen");
    auto dir = qEnvironmentVariable("EPOCH_SCREENSHOT_DIR");
    if (!dir.isEmpty())
        VERIFY(widget.grab().save(dir + "/" + name + ".png"));
}

}
