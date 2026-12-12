/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

class QEvent;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class Tab;
bool handle_dot_recent_tabs(BrowserWindow&, QWidget&, QEvent&);
void dot_recent_tab_activated(Tab&);

}
