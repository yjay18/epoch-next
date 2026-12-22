/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/ProviderRequest.h>
#include <Hub/ConnectionFromUI.h>
#include <LibCore/EventLoop.h>

namespace Hub {

void ConnectionFromUI::epoch_provider_request(u64 id, String preset, String kind, ByteString key, ByteString body, ByteString session_id)
{
    auto request = Epoch::request_provider(preset, kind, key, body,
        [this, id](ReadonlyBytes bytes) {
            async_epoch_provider_data(id, ByteString::copy(bytes));
        },
        [this, id](bool error, Optional<u32> code, ByteString error_body) {
            async_request_finished(id, error, code, {}, move(error_body));
            // Headers and size limits can terminate a stream before the request is over.
            // Never drop or stop the request while running one of its callbacks.
            Core::deferred_invoke([weak_this = make_weak_ptr<ConnectionFromUI>(), id] {
                if (weak_this)
                    weak_this->stop_request(id);
            });
        },
        session_id);
    if (!request) {
        async_request_finished(id, true, {}, {}, {});
        return;
    }
    m_requests.set(id, request.release_nonnull());
}

}
