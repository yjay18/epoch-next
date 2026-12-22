/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

class QAction;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class WebContentView;

QAction& epoch_notes_action(QWidget& toolbar);
void update_epoch_notes_icon(QWidget& toolbar);
void open_notes_dock(WebContentView&, StringView id = {});
void toggle_notes_dock(WebContentView&);
void fit_notes_dock(QWidget& tab);
void close_notes_dock(QWidget& tab);
BrowserWindow* notes_dock_window_for_page(u64 page_id);
void close_notes_dock_for_page(u64 page_id);
void finish_close_notes_dock_for_page(u64 page_id, bool only_if_closing = true);
void keep_notes_dock_for_page(u64 page_id);

}
