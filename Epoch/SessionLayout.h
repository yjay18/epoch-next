/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <LibURL/URL.h>

namespace Ladybird {

class BrowserWindow;
class SessionStore;
struct RestoredSessionWindow;
struct ClosedSessionUnit;

struct EpochWindowLayout {
    String record;
    // Pages being restored can be about:blank until the first navigation.
    // These are the URLs from Ladybird's own launch plan, never persisted here.
    HashMap<i64, URL::URL> opening;
};

Optional<String> encode_epoch_layout(BrowserWindow&);
BrowserWindow& restore_epoch_window(RestoredSessionWindow const&);
EpochWindowLayout read_epoch_layout(SessionStore&, RestoredSessionWindow const&);
EpochWindowLayout read_epoch_layout(SessionStore&, ClosedSessionUnit const&);
void restore_epoch_layout(BrowserWindow&, EpochWindowLayout const&);
void epoch_layout_changed(BrowserWindow&);
void flush_epoch_layout(BrowserWindow&);

}
