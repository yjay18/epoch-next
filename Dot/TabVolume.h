/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Types.h>

class QMenu;

namespace Ladybird {

class Tab;

u8 dot_tab_volume(Tab const&);
bool dot_tab_muted(Tab const&);
void set_dot_tab_muted(Tab&, bool);
void set_dot_tab_volume(Tab&, u8 percent);
void restore_dot_tab_volume(Tab&);
void show_dot_volume(Tab&);
void add_dot_volume_action(QMenu&, Tab&);

}
