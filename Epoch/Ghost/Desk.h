/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void show_epoch_ghosts(WebContentView&, StringView command, StringView input = {});
void pause_epoch_ghosts(BrowserWindow&);

}
