/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

class QBoxLayout;
class QMenu;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class Tab;

void add_dot_player_action(QMenu&, Tab&);
void open_dot_player(BrowserWindow&, Tab* preferred = nullptr);
void dot_player_audio_changed(BrowserWindow&);
void place_dot_sidebar_player(QWidget& column, QBoxLayout&, bool expanded);

}
