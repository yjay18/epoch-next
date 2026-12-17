/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

class QBoxLayout;
class QMenu;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class Tab;

void add_epoch_player_action(QMenu&, Tab&);
void open_epoch_player(BrowserWindow&, Tab* preferred = nullptr);
void epoch_player_audio_changed(BrowserWindow&);
void place_epoch_sidebar_player(QWidget& column, QBoxLayout&, bool expanded);

}
