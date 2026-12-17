/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class Tab;
class BrowserWindow;
class WebContentView;
class WebUIPages;
void register_visualizer_page(WebUIPages&);
void open_epoch_visualizer(WebContentView&, StringView input);
void visualize_tab(Tab&, bool mini);
void install_visualizer_shortcut(BrowserWindow&);

}
