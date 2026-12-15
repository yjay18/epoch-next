/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

class QAction;
class QWidget;

namespace Ladybird {

class BrowserWindow;

QAction& epoch_tools_action(QWidget& toolbar);
void update_epoch_tools_icon(QWidget& toolbar);
void show_epoch_tools(BrowserWindow&);

}
