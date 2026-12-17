/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace Epoch {

WEBVIEW_API void set_restyle_styles(Vector<String> origins, Vector<String> css_list);
WEBVIEW_API Optional<String> restyle_css_for_navigation(URL::URL const&);

}
