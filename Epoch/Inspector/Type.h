/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Epoch {
WEB_API void identify_type(Web::Page&, StringView command, StringBuilder& output);
}
