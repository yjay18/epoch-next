/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>

namespace Hub {

// A user reviewing a list of background tabs has not chosen to interrupt
// media or to unload other tabs sharing the same render process. Use the
// inactivity path, with its checks both now and when history has been saved.
Messages::HubServer::EpochSleepTabsResponse ConnectionFromUI::epoch_sleep_tabs(Vector<u64> view_ids, Vector<String> addresses, bool apply)
{
    Vector<u64> eligible;
    if (view_ids.size() > 256 || view_ids.size() != addresses.size())
        return eligible;
    auto now = MonotonicTime::now();
    constexpr auto reason = WebView::ViewImplementation::DiscardReason::Inactivity;
    for (size_t i = 0; i < view_ids.size(); ++i) {
        auto* view = find_view(view_ids[i]);
        if (!view || view->is_private() == WebView::IsPrivate::Yes || !view->has_traversable()
            || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials()
            || view->url().serialize() != addresses[i] || !view->may_be_discarded(reason, AK::Duration {}, now))
            continue;
        eligible.append(view_ids[i]);
        if (apply)
            view->request_discard(reason);
    }
    return eligible;
}

}
