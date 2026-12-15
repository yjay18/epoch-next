/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/StringView.h>

class QWidget;

namespace Ladybird {

class BrowserWindow;

QWidget* create_space_switcher(QWidget& parent);
void place_space_switcher(QWidget&, QWidget& parent, bool vertical, bool expanded);
bool open_epoch_landing(BrowserWindow&, StringView address);

}
