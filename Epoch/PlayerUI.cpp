/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::query_epoch_player(Vector<u64> views, Function<void(JsonValue)> callback)
{
    auto id = m_next_request_id++;
    m_epoch_player_requests.set(id, move(callback));
    async_epoch_player_query(id, move(views));
    return id;
}

u64 HubConnection::control_epoch_player(JsonObject command, Function<void(JsonValue)> callback)
{
    auto id = m_next_request_id++;
    m_epoch_player_requests.set(id, move(callback));
    async_epoch_player_command(id, move(command));
    return id;
}

void HubConnection::epoch_player_data(u64 id, JsonValue data)
{
    if (auto callback = m_epoch_player_requests.take(id); callback.has_value())
        (*callback)(move(data));
}

}
