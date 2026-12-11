/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/ProviderRequest.h>
#include <Hub/ConnectionFromUI.h>
#include <LibCore/EventLoop.h>

namespace Hub {

void ConnectionFromUI::dot_provider_request(u64 id, String preset, bool models, ByteString key, ByteString body)
{
    auto request = Dot::request_provider(preset, models, key, body,
        [this, id](ReadonlyBytes bytes) {
            async_dot_provider_data(id, ByteString::copy(bytes));
        },
        [this, id](bool error, Optional<u32> code) {
            async_request_finished(id, error, code, {}, {});
            // Headers and size limits can terminate a stream before the request is over.
            // Never drop or stop the request while running one of its callbacks.
            Core::deferred_invoke([weak_this = make_weak_ptr<ConnectionFromUI>(), id] {
                if (weak_this)
                    weak_this->stop_request(id);
            });
        });
    if (!request) {
        async_request_finished(id, true, {}, {}, {});
        return;
    }
    m_requests.set(id, request.release_nonnull());
}

}
