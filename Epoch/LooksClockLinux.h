/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QObject>

class QSocketNotifier;

namespace Epoch {

class LookClockLinuxWatcher final : public QObject {
    Q_OBJECT

public:
    LookClockLinuxWatcher(QObject& owner, void (*on_change)());
    virtual ~LookClockLinuxWatcher() override;

public slots:
    void on_prepare_for_sleep(bool going_to_sleep);

private:
    void arm_timer();

    void (*m_on_change)();
    int m_timer_fd { -1 };
    QSocketNotifier* m_notifier { nullptr };
};

}
