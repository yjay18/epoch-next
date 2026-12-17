/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

class QMenu;
namespace Ladybird {
class BrowserWindow;
class Tab;

namespace Snooze {

void add_action(QMenu&, Tab&);
void pick(Tab&);
void manage(BrowserWindow&);
void schedule();

}
}
