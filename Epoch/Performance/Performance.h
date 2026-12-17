/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <LibWebView/ProcessSnapshot.h>

namespace Ladybird {

class BrowserWindow;

namespace Performance {

using Source = Vector<WebView::ProcessSnapshot> (*)();
void install(Source);
void schedule();
void show(BrowserWindow&);
JsonObject configuration();
JsonObject sample();
JsonObject apply(u64 revision, u32 previous_idle, u32 idle, u32 goal);

}
}
