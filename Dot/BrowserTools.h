/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/StringView.h>

class QMenu;
namespace WebView {
struct ContextMenuRequest;
}

namespace Ladybird {
class WebContentView;

bool handle_dot_command(WebContentView&, StringView input);
void ask_about_page(WebContentView&, bool summary, StringView input = {});
void add_dot_page_actions(QMenu&, WebContentView&, WebView::ContextMenuRequest const&);
}
