/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/Forward.h>

namespace Epoch {

void extract_document(ByteString const&, StringBuilder&);
void project_watch(StringView, StringBuilder&);
void locate_highlights(StringView, StringBuilder&);

}
