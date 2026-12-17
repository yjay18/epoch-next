/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

class QEvent;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class Tab;
bool handle_epoch_recent_tabs(BrowserWindow&, QWidget&, QEvent&);
void epoch_recent_tab_activated(Tab&);

}
