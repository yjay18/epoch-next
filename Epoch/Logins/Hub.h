/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Memory.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Logins/Dispatch.h>
#include <Hub/ConnectionFromUI.h>
#include <LibWebView/ViewImplementation.h>

namespace Epoch::Logins {

inline void install()
{
    bind([](WebView::ViewImplementation const& source, URL::URL const& url, String const& username, ByteBuffer password) {
        ScopeGuard wipe = [&] { secure_zero(password.data(), password.size()); };
        if (auto* ui = Hub::ConnectionFromUI::the())
            ui->async_epoch_password_submitted(source.view_id(), url, username, move(password));
    });
}

}
