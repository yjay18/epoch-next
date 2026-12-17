/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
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

void epoch_trail_visit(RemoteView&, WebView::SessionHistorySnapshot const&);
void epoch_trail_title(RemoteView&, URL::URL const&, String const&);
void epoch_forget_trail(i64 session_tab);
void epoch_clear_trails();
void show_epoch_trail(Tab&);
void add_epoch_trail_action(QMenu&, Tab&);

}
