/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <LibWebView/AudioServerControlClient.h>

namespace WebView {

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

}
