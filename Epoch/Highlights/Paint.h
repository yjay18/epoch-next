/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>

namespace Web::Layout::RustFFI {
struct FfiTextFragmentIndicationRange;
}

namespace Epoch {

void append_page_highlights(Web::Layout::BegunRead const&, Web::DOM::Document&, Vector<Web::Layout::RustFFI::FfiTextFragmentIndicationRange>&);
void forget_page_highlights(Web::DOM::Document&);

WEB_API void page_highlights(Web::Page&, StringView command, StringBuilder& output, void (*locate)(StringView, StringBuilder&));

}
