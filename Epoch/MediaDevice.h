/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/Application.h>

namespace Epoch {

// A Qt test with a real Hub is not itself a headless client. Both kinds of
// test must discard audio at the device while exercising the ordinary mixer.
inline bool discard_audio_output()
{
    return WebView::Application::browser_options().headless_mode.has_value()
        || WebView::Application::web_content_options().is_test_mode == WebView::IsTestMode::Yes;
}

}
