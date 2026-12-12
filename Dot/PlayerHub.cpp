/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/MediaDevice.h>
#include <Dot/PlayerTransport.h>
#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibWebView/Application.h>

namespace Hub {

void ConnectionFromUI::dot_player_query(u64 request_id, Vector<u64> view_ids)
{
    Dot::PlayerTransport transport(WebView::Application::the().media_session_coordinator());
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
    result.set("silent"sv, Dot::discard_audio_output());
    async_dot_player_data(request_id, move(result));
}

void ConnectionFromUI::dot_player_command(u64 request_id, JsonValue command)
{
    bool sent = false;
    if (command.is_object()) {
        auto const& request = command.as_object();
        if (auto id = request.get_u64("view"sv); id.has_value()) {
            Dot::PlayerTransport transport(WebView::Application::the().media_session_coordinator());
            sent = transport.perform(find_view(*id), request);
        }
    }
    async_dot_player_data(request_id, sent);
}

}
