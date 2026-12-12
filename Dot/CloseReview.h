/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#pragma once

#include <QList>

namespace Ladybird {
class BrowserWindow;
class Tab;
void close_dot_selection(BrowserWindow&, QList<bool> const&, Tab* survivor = nullptr);
}
