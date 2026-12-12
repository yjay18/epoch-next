/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/String.h>
#include <LibURL/Forward.h>

class QMenu;

namespace WebView {

struct SessionHistorySnapshot;

}

namespace Ladybird {

class RemoteView;
class Tab;

void dot_trail_visit(RemoteView&, WebView::SessionHistorySnapshot const&);
void dot_trail_title(RemoteView&, URL::URL const&, String const&);
void dot_forget_trail(i64 session_tab);
void dot_clear_trails();
void show_dot_trail(Tab&);
void add_dot_trail_action(QMenu&, Tab&);

}
