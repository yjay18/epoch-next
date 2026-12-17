/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void toggle_epoch_dictation(WebContentView&);
void stop_epoch_dictation(WebContentView* only_for = nullptr);
void install_epoch_dictation_shortcut(BrowserWindow&);
bool epoch_dictation_active();

}
