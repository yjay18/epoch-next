/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/StringView.h>

class QMenu;
class QString;

namespace Ladybird {

class BrowserWindow;
class Tab;

void add_dot_split_menu(QMenu&, Tab&);
bool dot_has_split(Tab&);
void dot_tab_activated(Tab&);
void dot_tab_leaving(Tab&);
void refresh_dot_split(Tab&);
QString dot_split_action(Tab&, StringView operation, Tab* other = nullptr);
JsonArray dot_split_slots(BrowserWindow&);
void restore_dot_splits(BrowserWindow&, JsonArray const& splits, JsonArray const& tabs);

}
