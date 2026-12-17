/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Memory.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Logins/Dispatch.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch::Logins {

static Handler s_handler;

void bind(Handler handler)
{
    s_handler = handler;
}

void dispatch(WebView::ViewImplementation& view, URL::URL const& url, String const& username, ByteBuffer password)
{
    ScopeGuard wipe = [&] { secure_zero(password.data(), password.size()); };
    if (!s_handler || view.is_private() == WebView::IsPrivate::Yes || view.is_epoch_agent_controlled())
        return;
    s_handler(view, url, username, move(password));
}

}
