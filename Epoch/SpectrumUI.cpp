/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::request_epoch_spectrum(u64 view_id, u64 session, bool with_clock, Function<void(ByteString, Optional<u64>)> callback)
{
    auto id = m_next_request_id++;
    m_epoch_spectrum_requests.set(id, move(callback));
    async_epoch_request_spectrum(view_id, session, id, false, with_clock);
    return id;
}

void HubConnection::stop_epoch_spectrum(u64 view_id, u64 session, u64 pending)
{
    if (pending)
        m_epoch_spectrum_requests.remove(pending);
    async_epoch_request_spectrum(view_id, session, 0, true, false);
}

void HubConnection::epoch_spectrum(u64 id, ByteString levels, Optional<u64> position_ms)
{
    if (auto callback = m_epoch_spectrum_requests.take(id); callback.has_value())
        (*callback)(move(levels), position_ms);
}

}
