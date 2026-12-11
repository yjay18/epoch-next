/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::stream_dot_provider(String provider, bool models, ByteString key, ByteString body, Function<void(ReadonlyBytes)> chunk, Function<void(RequestResponse)> finish)
{
    auto id = m_next_request_id++;
    m_dot_streams.set(id, move(chunk));
    m_requests.set(id, move(finish));
    async_dot_provider_request(id, move(provider), models, move(key), move(body));
    return id;
}

void HubConnection::dot_provider_data(u64 id, ByteString bytes)
{
    // A chunk handler may cancel itself, so take it out during dispatch.
    if (auto chunk = m_dot_streams.take(id); chunk.has_value()) {
        (*chunk)(bytes.bytes());
        if (m_requests.contains(id))
            m_dot_streams.set(id, chunk.release_value());
    }
}

}
