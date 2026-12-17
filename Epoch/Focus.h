/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

namespace Ladybird {
class BrowserWindow;
class Tab;
class WebContentView;

namespace Focus {
void schedule(BrowserWindow&);
void open(BrowserWindow&);
void changed(Tab&);
void restore(BrowserWindow&);
bool hides_chat(WebContentView const&);
}

}
