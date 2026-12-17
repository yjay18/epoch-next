/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/StringBuilder.h>
#include <AK/StringView.h>
#include <LibWeb/Forward.h>

namespace Epoch {

WEB_API bool has_active_restyle(Web::DOM::Document const&);
WEB_API void note_restyle_sheet(Web::DOM::Document&, u64 handle, String css);
WEB_API void forget_restyle_sheet(Web::DOM::Document const&);
WEB_API void clear_restyle_sheet(Web::DOM::Document&);
WEB_API void recheck_restyle_on_element(Web::DOM::Element&);
WEB_API void restyle_document(Web::Page&, StringView command, StringBuilder& output);

}
