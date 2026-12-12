/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::query_dot_player(Vector<u64> views, Function<void(JsonValue)> callback)
{
    auto id = m_next_request_id++;
    m_dot_player_requests.set(id, move(callback));
    async_dot_player_query(id, move(views));
    return id;
}

u64 HubConnection::control_dot_player(JsonObject command, Function<void(JsonValue)> callback)
{
    auto id = m_next_request_id++;
    m_dot_player_requests.set(id, move(callback));
    async_dot_player_command(id, move(command));
    return id;
}

void HubConnection::dot_player_data(u64 id, JsonValue data)
{
    if (auto callback = m_dot_player_requests.take(id); callback.has_value())
        (*callback)(move(data));
}

}
