/*
 * Copyright (c) 2026-present, the Dot developers.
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

struct DotWindowLayout {
    String record;
    // Pages being restored can be about:blank until the first navigation.
    // These are the URLs from Ladybird's own launch plan, never persisted here.
    HashMap<i64, URL::URL> opening;
};

Optional<String> encode_dot_layout(BrowserWindow&);
BrowserWindow& restore_dot_window(RestoredSessionWindow const&);
DotWindowLayout read_dot_layout(SessionStore&, RestoredSessionWindow const&);
DotWindowLayout read_dot_layout(SessionStore&, ClosedSessionUnit const&);
void restore_dot_layout(BrowserWindow&, DotWindowLayout const&);
void dot_layout_changed(BrowserWindow&);
void flush_dot_layout(BrowserWindow&);

}
