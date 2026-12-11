/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/AudioServerControlClient.h>

namespace WebView {

AudioServerControlClient::AudioServerControlClient(NonnullOwnPtr<IPC::Transport> transport)
    : IPC::ConnectionToServer<AudioServerControlClientEndpoint, AudioServerControlEndpoint>(*this, move(transport))
{
}

AudioServerControlClient::~AudioServerControlClient() = default;

void AudioServerControlClient::die()
{
    auto requests = move(m_dot_requests);
    for (auto& it : requests)
        it.value.callback({});
    // The holder launches a new AudioServer when it next connects a client; the clients of this one hear about it from
    // their own connections.
    if (on_death)
        on_death();
}

void AudioServerControlClient::request_dot_spectrum(u64 tab_id, Audio::PlaybackGroupId group, u64 session, bool stop, Function<void(ByteString)> callback)
{
    auto id = m_next_dot_request++;
    if (stop) {
        m_dot_requests.remove(session);
    } else {
        if (m_dot_requests.size() >= 4 && !m_dot_requests.contains(session))
            return callback({});
        m_dot_requests.set(session, SpectrumRequest { id, move(callback) });
    }
    async_dot_request_spectrum(tab_id, group, session, id, stop);
}

void AudioServerControlClient::dot_spectrum(u64 session, u64 request_id, ByteString levels)
{
    if (auto request = m_dot_requests.get(session); request.has_value() && request->id == request_id) {
        auto callback = move(request->callback);
        m_dot_requests.remove(session);
        callback(move(levels));
    }
}

void AudioServerControlClient::capture_requested(u64 tab_id, u64 request_id, ByteString device_id, Audio::PlaybackGroupId group)
{
    if (on_capture_requested)
        on_capture_requested(tab_id, request_id, device_id, group);
}

void AudioServerControlClient::playback_group_audibility_changed(u64 tab_id, Audio::PlaybackGroupId group, Audio::Audibility audibility)
{
    // Reports queued before the connection closed still arrive, from an AudioServer that is gone.
    if (!is_open())
        return;
    if (on_playback_group_audibility_changed)
        on_playback_group_audibility_changed(tab_id, group, audibility);
}

void AudioServerControlClient::capture_activity_changed(u64 tab_id, Audio::PlaybackGroupId group, bool capturing)
{
    if (!is_open())
        return;
    if (on_capture_activity_changed)
        on_capture_activity_changed(tab_id, group, capturing);
}

}
