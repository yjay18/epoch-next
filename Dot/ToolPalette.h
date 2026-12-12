/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

class QAction;
class QWidget;

namespace Ladybird {

class BrowserWindow;

QAction& dot_tools_action(QWidget& toolbar);
void show_dot_tools(BrowserWindow&);

}
