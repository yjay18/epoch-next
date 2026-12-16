/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>

namespace Epoch {

struct PdfExtract {
    String text;
    u32 shown_pages { 0 };
    u32 total_pages { 0 };
    bool truncated { false };
};

Optional<PdfExtract> extract_pdf_text(StringView path, size_t max_bytes);

}
