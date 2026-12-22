/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::stream_epoch_provider(String provider, String kind, ByteString key, ByteString body, ByteString session_id, Function<void(ReadonlyBytes)> chunk, Function<void(RequestResponse)> finish)
{
    auto id = m_next_request_id++;
    m_epoch_streams.set(id, move(chunk));
    m_requests.set(id, move(finish));
    async_epoch_provider_request(id, move(provider), move(kind), move(key), move(body), move(session_id));
    return id;
}

void HubConnection::epoch_provider_data(u64 id, ByteString bytes)
{
    // A chunk handler may cancel itself, so take it out during dispatch.
    if (auto chunk = m_epoch_streams.take(id); chunk.has_value()) {
        (*chunk)(bytes.bytes());
        if (m_requests.contains(id))
            m_epoch_streams.set(id, chunk.release_value());
    }
}

}
