/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Types.h>

class QMenu;

namespace Ladybird {

class Tab;

u8 epoch_tab_volume(Tab const&);
bool epoch_tab_muted(Tab const&);
void set_epoch_tab_muted(Tab&, bool);
void set_epoch_tab_volume(Tab&, u8 percent);
void restore_epoch_tab_volume(Tab&);
void show_epoch_volume(Tab&);
void add_epoch_volume_action(QMenu&, Tab&);

}
