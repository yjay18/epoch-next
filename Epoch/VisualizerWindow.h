/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <QPointer>

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebContentView;

namespace Visuals {

bool audible(Tab&);
JsonObject source_row(Tab&);
bool launch(BrowserWindow&, Tab* source, bool mini, Optional<String> design, Optional<u64> from = {});
void visit(Tab&);
WebContentView* floating_view(u64 receiver);
Tab* floating_source(u64 receiver);
bool dismiss(u64 receiver);
bool can_reuse(u64 receiver);
bool showing(u64 receiver, u64 source);
bool deliver(u64 receiver);
struct PlaybackSnapshot {
    u64 source { 0 };
    u64 frames { 0 };
    bool metering { false };
};
PlaybackSnapshot playback_for_testing(u64 receiver);

}

}
