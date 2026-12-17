/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/LooksClock.h>
#include <Epoch/LooksClockLinux.h>

#include <QDBusConnection>
#include <QSocketNotifier>
#include <cstdint>
#include <errno.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

#ifndef TFD_TIMER_CANCEL_ON_SET
#    define TFD_TIMER_CANCEL_ON_SET (1 << 1)
#endif

namespace Epoch {

LookClockLinuxWatcher::LookClockLinuxWatcher(QObject& owner, void (*on_change)())
    : QObject(&owner)
    , m_on_change(on_change)
{
    m_timer_fd = ::timerfd_create(CLOCK_REALTIME, TFD_NONBLOCK | TFD_CLOEXEC);
    if (m_timer_fd >= 0) {
        arm_timer();
        m_notifier = new QSocketNotifier(m_timer_fd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, [this] {
            uint64_t expirations = 0;
            ssize_t read_bytes = ::read(m_timer_fd, &expirations, sizeof(expirations));
            if (read_bytes < 0 && errno != ECANCELED)
                return;
            arm_timer();
            if (m_on_change)
                m_on_change();
        });
    }

    QDBusConnection::systemBus().connect(
        QStringLiteral("org.freedesktop.login1"),
        QStringLiteral("/org/freedesktop/login1"),
        QStringLiteral("org.freedesktop.login1.Manager"),
        QStringLiteral("PrepareForSleep"),
        this,
        SLOT(on_prepare_for_sleep(bool)));
}

LookClockLinuxWatcher::~LookClockLinuxWatcher()
{
    if (m_notifier)
        m_notifier->setEnabled(false);
    if (m_timer_fd >= 0) {
        ::close(m_timer_fd);
        m_timer_fd = -1;
    }
}

void LookClockLinuxWatcher::on_prepare_for_sleep(bool going_to_sleep)
{
    if (going_to_sleep)
        return;
    arm_timer();
    if (m_on_change)
        m_on_change();
}

void LookClockLinuxWatcher::arm_timer()
{
    if (m_timer_fd < 0)
        return;
    struct timespec now {};
    if (::clock_gettime(CLOCK_REALTIME, &now) != 0)
        return;
    struct itimerspec spec {};
    spec.it_value.tv_sec = now.tv_sec + 86400LL * 365;
    spec.it_value.tv_nsec = 0;
    ::timerfd_settime(m_timer_fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &spec, nullptr);
}

void watch_look_clock(QObject& owner, void (*on_change)())
{
    if (on_change)
        new LookClockLinuxWatcher(owner, on_change);
}

}
