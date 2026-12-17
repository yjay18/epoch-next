/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

class QPainter;
class QRectF;

namespace Ladybird {

class TabBar;
void install_epoch_selection(TabBar&);
void paint_epoch_selection(QPainter&, QRectF const&, bool vertical);

}
