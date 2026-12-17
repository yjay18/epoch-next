/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/MediaDevice.h>
#include <Epoch/PlayerTransport.h>
#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibWebView/Application.h>

namespace Hub {

void ConnectionFromUI::epoch_player_query(u64 request_id, Vector<u64> view_ids)
{
    Epoch::PlayerTransport transport(WebView::Application::the().media_session_coordinator());
    JsonArray sessions;
    if (view_ids.size() <= 512) {
        for (auto id : view_ids) {
            if (auto row = transport.describe(find_view(id)); row.has_value())
                sessions.must_append(row.release_value());
            if (sessions.size() == 32)
                break;
        }
    }
    JsonObject result;
    result.set("sessions"sv, move(sessions));
    result.set("silent"sv, Epoch::discard_audio_output());
    async_epoch_player_data(request_id, move(result));
}

void ConnectionFromUI::epoch_player_command(u64 request_id, JsonValue command)
{
    bool sent = false;
    if (command.is_object()) {
        auto const& request = command.as_object();
        if (auto id = request.get_u64("view"sv); id.has_value()) {
            Epoch::PlayerTransport transport(WebView::Application::the().media_session_coordinator());
            sent = transport.perform(find_view(*id), request);
        }
    }
    async_epoch_player_data(request_id, sent);
}

}
