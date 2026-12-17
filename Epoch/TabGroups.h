/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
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

JsonArray epoch_group_slots(BrowserWindow&);
void restore_epoch_groups(BrowserWindow&, JsonArray const&);
QString epoch_group_action(BrowserWindow&, StringView operation, JsonObject request = {});
void ask_for_epoch_group(Tab&);
void ungroup_epoch_tabs(Tab&);
void add_epoch_group_menu(QMenu&, Tab&);
void epoch_groups_changed(TabBar&);
void epoch_group_replace(Tab&, Tab&);
void epoch_group_detach(Tab&);
void reveal_epoch_group(TabBar&, int index);
void paint_epoch_group_mark(QPainter&, Tab&, QRectF const&, bool vertical);
bool paint_epoch_group_name(QPainter&, Tab&, QRect& contents, QFont const&);
bool epoch_group_pressed(Tab&, int x);

}
