/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/StringView.h>

class QMenu;

namespace Ladybird {

class BrowserWindow;
class WebContentView;
class WebUIPages;
enum class ShowWindow;

void register_spaces_page(WebUIPages&);
Optional<u64> epoch_owner_view_id(u64 page_id);
BrowserWindow* regular_window_for_epoch_page(u64 page_id);
JsonObject epoch_window_tabs(BrowserWindow&);
BrowserWindow* open_epoch_space(JsonObject const& space, ShowWindow);
void restore_epoch_space(BrowserWindow&, String const& revision);
bool handle_epoch_tab_command(WebContentView&, StringView address);
void add_epoch_tools_menu(QMenu&, BrowserWindow&);

}
