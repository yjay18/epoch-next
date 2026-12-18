/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <LibURL/URL.h>
#include <LibWebCommon/WebExtensions/ContentScripts.h>
#include <LibWebView/Forward.h>

namespace WebView {

WEBVIEW_API Optional<String> ai_marked_site_for_link(URL::URL const&);
WEBVIEW_API Optional<String> ai_marked_policy_json_for_document(URL::URL const& frame_url, URL::URL const& top_url);
WEBVIEW_API Optional<Web::WebExtensions::ContentScriptsOfExtension> ai_marked_content_scripts_for_document(URL::URL const& frame_url, URL::URL const& top_url);
WEBVIEW_API Optional<Web::WebExtensions::ContentInjection> ai_marked_live_injection_for_document(URL::URL const& frame_url, URL::URL const& top_url);

}
