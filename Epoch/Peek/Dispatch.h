/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <LibWebCommon/HTML/PreparedNavigationDescriptor.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace Epoch::Peek {

using Handler = void (*)(WebView::ViewImplementation const&, Web::HTML::PreparedNavigationDescriptor);
WEBVIEW_API void bind(Handler);
bool dispatch(WebView::ViewImplementation&, Web::HTML::PreparedNavigationDescriptor&, Function<bool()> take_input);

}
