/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Vector.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

inline constexpr size_t maximum_content_blocker_includes = 20;
inline constexpr size_t maximum_expanded_content_blocker_list_size = 15 * MiB;

WEBVIEW_API bool content_blocker_include_scheme_allowed(URL::URL const&);
WEBVIEW_API Optional<StringView> parse_content_blocker_include_line(StringView line);
WEBVIEW_API ErrorOr<Vector<String>> extract_content_blocker_includes(ReadonlyBytes list_bytes);
WEBVIEW_API Optional<URL::URL> resolve_content_blocker_include_url(URL::URL const& base_url, StringView filename);
WEBVIEW_API bool content_blocker_include_redirect_allowed(URL::URL const& base_url, URL::URL const& redirect_url);
WEBVIEW_API ErrorOr<ByteBuffer> expand_content_blocker_includes(ReadonlyBytes top_level_bytes, HashMap<String, ByteBuffer> const& includes);

}
