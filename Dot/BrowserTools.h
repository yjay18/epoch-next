/*
 * Copyright (c) 2026-present, the Dot developers.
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

void show_dot_notice(WebContentView&, QString const&);
bool handle_dot_command(WebContentView&, StringView input);
void ask_about_page(WebContentView&, bool summary, StringView input = {});
void add_dot_page_actions(QMenu&, WebContentView&, WebView::ContextMenuRequest const&);
}
