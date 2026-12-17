/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

class QAction;
class QWidget;

namespace Ladybird {

class WebContentView;

QAction& epoch_chat_action(QWidget& toolbar);
void update_epoch_chat_icon(QWidget& toolbar);
void open_chat_dock(WebContentView&, StringView context = {}, bool summary = false);
void toggle_chat_dock(WebContentView&);
void fit_chat_dock(QWidget& tab);
void close_chat_dock(QWidget& tab);

}
