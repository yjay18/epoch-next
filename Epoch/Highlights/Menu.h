/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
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

void epoch_visit_highlights(WebContentView&);
void add_epoch_highlight_actions(QMenu&, WebContentView&, WebView::ContextMenuRequest const&);
bool epoch_wait_for_highlight_menu(QPointer<QMenu>&, QMenu&, QPoint const&);
void epoch_forget_highlights(URL::URL const&, bool entire_site);
void epoch_clear_highlights(UnixDateTime since);

}
