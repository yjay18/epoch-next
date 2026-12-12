/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#pragma once

#include <AK/Time.h>
#include <QPointer>

class QMenu;
class QPoint;
namespace URL {
class URL;
}
namespace WebView {
struct ContextMenuRequest;
}

namespace Ladybird {
class WebContentView;

void dot_visit_highlights(WebContentView&);
void add_dot_highlight_actions(QMenu&, WebContentView&, WebView::ContextMenuRequest const&);
bool dot_wait_for_highlight_menu(QPointer<QMenu>&, QMenu&, QPoint const&);
void dot_forget_highlights(URL::URL const&, bool entire_site);
void dot_clear_highlights(UnixDateTime since);

}
