/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/Vector.h>
#include <QIcon>

namespace Ladybird {

class BrowserWindow;

struct SleepChoice {
    u64 view_id;
    int number;
    String address;
    QString title;
    QString host;
    QIcon icon;
    bool duplicate;
};

struct SleepReview {
    Vector<SleepChoice> choices;
    int loaded { 0 };
    int asleep { 0 };
    QString error;
};

SleepReview epoch_sleep_review(BrowserWindow&, bool duplicates);
size_t request_epoch_sleep(BrowserWindow&, Vector<SleepChoice> const& selection, bool duplicates);
void show_epoch_sleep_review(BrowserWindow&, bool duplicates);

}
