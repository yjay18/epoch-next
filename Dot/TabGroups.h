/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/StringView.h>

class QFont;
class QMenu;
class QPainter;
class QRect;
class QRectF;
class QString;

namespace Ladybird {

class BrowserWindow;
class Tab;
class TabBar;

JsonArray dot_group_slots(BrowserWindow&);
void restore_dot_groups(BrowserWindow&, JsonArray const&);
QString dot_group_action(BrowserWindow&, StringView operation, JsonObject request = {});
void ask_for_dot_group(Tab&);
void ungroup_dot_tabs(Tab&);
void add_dot_group_menu(QMenu&, Tab&);
void dot_groups_changed(TabBar&);
void dot_group_replace(Tab&, Tab&);
void dot_group_detach(Tab&);
void reveal_dot_group(TabBar&, int index);
void paint_dot_group_mark(QPainter&, Tab&, QRectF const&, bool vertical);
bool paint_dot_group_name(QPainter&, Tab&, QRect& contents, QFont const&);
bool dot_group_pressed(Tab&, int x);

}
