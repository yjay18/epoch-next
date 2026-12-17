/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Epoch {

// Fills a saved login into the top-level document's sign-in fields. Answers only
// {"filled":"both"|"password"|"username"|"none"}; never reads a field's value.
WEB_API void fill_login(Web::Page&, StringView command, StringBuilder& output);

// Captures a top-level HTTPS/loopback password form submission once so the UI
// can offer Save/Update. Subframes, non-web schemes, and sensitive hints stay out.
WEB_API void observe_submitted_form(Web::HTML::HTMLFormElement&);

}
