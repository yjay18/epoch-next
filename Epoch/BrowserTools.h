/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

class QMenu;
class QString;
namespace WebView {
struct ContextMenuRequest;
}

namespace Ladybird {
class WebContentView;

void show_epoch_notice(WebContentView&, QString const&);
bool handle_epoch_command(WebContentView&, StringView input);
void ask_about_page(WebContentView&, bool summary, StringView input = {});
void add_epoch_page_actions(QMenu&, WebContentView&, WebView::ContextMenuRequest const&);
}
