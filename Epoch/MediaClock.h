/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/MediaSessionCoordinator.h>
#include <math.h>

namespace Epoch {

// Keep artwork, page metadata and track identity in the Hub. This is called
// only after checking the source and only for the selected tab's own clock.
inline Optional<u64> playback_position_ms(WebView::NowPlayingState const& state, MonotonicTime now)
{
    if (!state.position.has_value())
        return {};
    auto const& clock = *state.position;
    if (!isfinite(clock.duration) || !isfinite(clock.position) || !isfinite(clock.playback_rate)
        || clock.duration <= 0 || clock.position < 0 || clock.position > clock.duration)
        return {};
    auto seconds = clock.position;
    if (state.playback_state == Web::Bindings::MediaSessionPlaybackState::Playing) {
        auto elapsed = (now - clock.last_position_updated_time).to_seconds_f64();
        seconds += max(0., elapsed) * clock.playback_rate;
    }
    if (!isfinite(seconds))
        return {};
    seconds = clamp(seconds, 0., clock.duration);
    if (seconds > 86400.)
        return {};
    return static_cast<u64>(round(seconds * 1000.));
}

inline Optional<u64> playback_position_ms(WebView::MediaSessionCoordinator const& coordinator, u64 view_id, MonotonicTime now)
{
    if (auto state = coordinator.state_for_view(view_id); state.has_value())
        return playback_position_ms(*state, now);
    return {};
}

}
