/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/MediaClock.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch {

// Keep the site address and the original metadata in the Hub. Its reply
// contains the native controls that are safe to offer for this track.
class PlayerTransport {
public:
    using Action = Web::Bindings::MediaSessionAction;

    explicit PlayerTransport(WebView::MediaSessionCoordinator& media)
        : m_media(media)
    {
    }

    Optional<JsonValue> describe(WebView::ViewImplementation* view) const
    {
        auto source = current(view);
        if (!source.has_value())
            return {};
        auto result = answer("player:describe"sv, source.release_value());
        if (!result.has_value() || !result->is_object())
            return {};
        return result;
    }

    bool perform(WebView::ViewImplementation* view, JsonObject const& command) const
    {
        auto source = current(view);
        if (!source.has_value())
            return false;
        JsonObject request = command;
        request.set("current"sv, source.release_value());
        auto reply = answer("player:action"sv, move(request));
        if (!reply.has_value() || !reply->is_object())
            return false;
        auto& plan = reply->as_object();
        auto name = plan.get_string("action"sv);
        if (!name.has_value())
            return false;
        for (auto const& binding : bindings) {
            if (binding.name != *name)
                continue;
            Optional<double> offset;
            Optional<double> target;
            if (auto ms = plan.get_u64("offset"sv); ms.has_value())
                offset = *ms / 1000.;
            if (auto ms = plan.get_u64("position"sv); ms.has_value())
                target = *ms / 1000.;
            m_media.handle_action_for_view(view->view_id(), binding.action, offset, target);
            return true;
        }
        return false;
    }

private:
    struct Binding {
        StringView name;
        Action action;
    };

    static constexpr Binding bindings[] = {
        { "play"sv, Action::Play },
        { "pause"sv, Action::Pause },
        { "previous"sv, Action::Previoustrack },
        { "next"sv, Action::Nexttrack },
        { "back"sv, Action::Seekbackward },
        { "forward"sv, Action::Seekforward },
        { "seek"sv, Action::Seekto },
    };

    Optional<JsonObject> current(WebView::ViewImplementation* view) const
    {
        if (!view || !view->has_traversable() || view->is_private() == WebView::IsPrivate::Yes
            || view->is_capturing_audio() || view->is_capturing_video()
            || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials())
            return {};
        auto source = m_media.source_for_view(view->view_id());
        if (!source.has_value() || source->is_private)
            return {};
        auto state = m_media.state_for_view(view->view_id());
        if (!state.has_value())
            return {};
        auto address = view->url().serialize();
        if (address.bytes().size() > 8192)
            return {};
        JsonObject data;
        data.set("private"sv, false);
        data.set("capture"sv, false);
        data.set("view"sv, view->view_id());
        data.set("source"sv, source->page_id.value());
        data.set("activation"sv, state->activation_counter);
        data.set("address"sv, move(address));
        data.set("title"sv, state->title.bytes().size() <= 2048 ? state->title : String {});
        data.set("artist"sv, state->artist.bytes().size() <= 1024 ? state->artist : String {});
        data.set("playing"sv, state->playback_state == Web::Bindings::MediaSessionPlaybackState::Playing);
        if (auto position = playback_position_ms(*state, MonotonicTime::now()); position.has_value() && state->position->duration <= 86400.) {
            data.set("position"sv, *position);
            data.set("duration"sv, static_cast<u64>(round(state->position->duration * 1000.)));
        }
        JsonArray actions;
        for (auto const& binding : bindings) {
            if (state->supported_actions.contains_slow(binding.action))
                actions.must_append(MUST(String::from_utf8(binding.name)));
        }
        if (actions.is_empty())
            return {};
        data.set("actions"sv, move(actions));
        return data;
    }

    WebView::MediaSessionCoordinator& m_media;
};

}
