/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class BrowserWindow;
class Tab;

bool handle_epoch_window_action(BrowserWindow&, Tab&, StringView);

}
