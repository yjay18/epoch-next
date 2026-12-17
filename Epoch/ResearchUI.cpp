/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/HubConnection.h>

namespace Ladybird {

u64 HubConnection::fetch_epoch_research(u64 web_ui_id, String address, Function<void(RequestResponse)> finish)
{
    auto id = m_next_request_id++;
    m_requests.set(id, move(finish));
    async_epoch_research_fetch(web_ui_id, id, move(address));
    return id;
}

}
