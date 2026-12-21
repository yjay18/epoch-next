/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class BrowserWindow;
class Tab;

void show_epoch_new_tab_picker(BrowserWindow&);
bool handle_epoch_window_action(BrowserWindow&, Tab&, StringView);

}
