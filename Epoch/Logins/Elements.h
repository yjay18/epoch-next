/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Epoch {

// Fills a saved login into the top-level document's sign-in fields. Answers only
// {"filled":"both"|"password"|"username"|"none"}; never reads a field's value.
WEB_API void fill_login(Web::Page&, StringView command, StringBuilder& output);

}
