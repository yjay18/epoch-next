/*
 * Copyright (c) 2026-present, the Dot developers.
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
Optional<u64> dot_owner_view_id(u64 page_id);
BrowserWindow* regular_window_for_dot_page(u64 page_id);
JsonObject dot_window_tabs(BrowserWindow&);
BrowserWindow* open_dot_space(JsonObject const& space, ShowWindow);
void restore_dot_space(BrowserWindow&, String const& revision);
bool handle_dot_tab_command(WebContentView&, StringView address);
void add_dot_tools_menu(QMenu&, BrowserWindow&);

}
