/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/WebContentView.h>

namespace Ladybird::Ghost {

// Keep the renderer alive when moving between watching and takeover. A
// task is not a regular tab and never gets an opener or a session entry.
inline WebContentView* create_view(QWidget& host)
{
    WebContentViewInitialState state;
    state.is_private = WebView::IsPrivate::Yes;
    state.maximum_frames_per_second = 24;
    state.is_tab = false;
    state.epoch_task = true;
    auto* view = new WebContentView(&host, {}, state);
    if (!view->view_id()) {
        delete view;
        return nullptr;
    }
    view->setObjectName("epochTaskView");
    view->setAcceptDrops(false);
    view->setContextMenuPolicy(Qt::NoContextMenu);
    view->set_window_position({ host.window()->x(), host.window()->y() });
    view->set_window_size({ host.window()->width(), host.window()->height() });
    if (view->page_mute_state() != Web::HTML::MuteState::Muted)
        view->toggle_page_mute_state();
    view->on_request_alert = [view](auto const&) { view->alert_closed(); };
    view->on_request_confirm = [view](auto const&) { view->confirm_closed(false); };
    view->on_request_prompt = [view](auto const&, auto const&) { view->prompt_closed({}); };
    return view;
}

}
