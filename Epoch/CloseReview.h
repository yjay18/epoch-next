/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QList>

namespace Ladybird {
class BrowserWindow;
class Tab;
void close_epoch_selection(BrowserWindow&, QList<bool> const&, Tab* survivor = nullptr);
}
