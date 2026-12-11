/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::request_dot_spectrum(u64 view_id, u64 session, Function<void(ByteString)> callback)
{
    auto id = m_next_request_id++;
    m_dot_spectrum_requests.set(id, move(callback));
    async_dot_request_spectrum(view_id, session, id, false);
    return id;
}

void HubConnection::stop_dot_spectrum(u64 view_id, u64 session, u64 pending)
{
    if (pending)
        m_dot_spectrum_requests.remove(pending);
    async_dot_request_spectrum(view_id, session, 0, true);
}

void HubConnection::dot_spectrum(u64 id, ByteString levels)
{
    if (auto callback = m_dot_spectrum_requests.take(id); callback.has_value())
        (*callback)(move(levels));
}

}
