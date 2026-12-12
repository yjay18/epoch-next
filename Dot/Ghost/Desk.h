/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void show_dot_ghosts(WebContentView&, StringView command, StringView input = {});
void pause_dot_ghosts(BrowserWindow&);

}
