/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Epoch {

WEB_API void task_document(Web::Page&, StringView operation, StringBuilder& output);
WEB_API void agent_document(Web::Page&, StringView operation, StringBuilder& output);

}
