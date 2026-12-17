/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/AudioServerControlClient.h>

namespace WebView {

void AudioServerControlClient::request_epoch_spectrum(u64 tab_id, Audio::PlaybackGroupId group, u64 session, bool stop, Function<void(ByteString)> callback)
{
    auto id = m_next_epoch_request++;
    if (stop) {
        m_epoch_requests.remove(session);
    } else {
        if (m_epoch_requests.size() >= 4 && !m_epoch_requests.contains(session))
            return callback({});
        m_epoch_requests.set(session, SpectrumRequest { id, move(callback) });
    }
    async_epoch_request_spectrum(tab_id, group, session, id, stop);
}

void AudioServerControlClient::epoch_spectrum(u64 session, u64 request_id, ByteString levels)
{
    if (auto request = m_epoch_requests.get(session); request.has_value() && request->id == request_id) {
        auto callback = move(request->callback);
        m_epoch_requests.remove(session);
        callback(move(levels));
    }
}

}
