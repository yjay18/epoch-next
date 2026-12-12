/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#pragma once

class QPainter;
class QRectF;

namespace Ladybird {

class TabBar;
void install_dot_selection(TabBar&);
void paint_dot_selection(QPainter&, QRectF const&, bool vertical);

}
