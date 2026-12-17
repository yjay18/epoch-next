/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/StringView.h>

class QMenu;
class QString;

namespace Ladybird {

class BrowserWindow;
class Tab;

void add_epoch_split_menu(QMenu&, Tab&);
bool epoch_has_split(Tab&);
void epoch_tab_activated(Tab&);
void epoch_tab_leaving(Tab&);
void refresh_epoch_split(Tab&);
QString epoch_split_action(Tab&, StringView operation, Tab* other = nullptr);
JsonArray epoch_split_slots(BrowserWindow&);
void restore_epoch_splits(BrowserWindow&, JsonArray const& splits, JsonArray const& tabs);

}
