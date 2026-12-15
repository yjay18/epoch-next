/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <Epoch/ProviderRequest.h>
#include <Hub/ConnectionFromUI.h>
#include <LibCore/EventLoop.h>

namespace Hub {

void ConnectionFromUI::epoch_provider_request(u64 id, String preset, bool models, ByteString key, ByteString body)
{
    auto request = Epoch::request_provider(preset, models, key, body,
        [this, id](ReadonlyBytes bytes) {
            async_epoch_provider_data(id, ByteString::copy(bytes));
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
