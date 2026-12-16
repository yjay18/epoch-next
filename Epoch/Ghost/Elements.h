/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Epoch {

WEB_API void task_document(Web::Page&, StringView operation, StringBuilder& output);
WEB_API void agent_document(Web::Page&, StringView operation, StringBuilder& output);

}
