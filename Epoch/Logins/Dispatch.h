/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/String.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace Epoch::Logins {

using Handler = void (*)(WebView::ViewImplementation const&, URL::URL const&, String const&, ByteBuffer);
WEBVIEW_API void bind(Handler);
void dispatch(WebView::ViewImplementation&, URL::URL const&, String const&, ByteBuffer);

}
