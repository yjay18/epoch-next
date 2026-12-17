/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <Epoch/Core/Export.h>

namespace Epoch {

struct PdfExtract {
    String text;
    u32 shown_pages { 0 };
    u32 total_pages { 0 };
    bool truncated { false };
};

Optional<PdfExtract> extract_pdf_text(StringView path, size_t max_bytes);
EPOCH_API Optional<PdfExtract> extract_pdf_text_portable(StringView path, size_t max_bytes);
// The Rust extractor's JSON answer, and its parser. A child process prints the first; see ChatPdf.cpp.
EPOCH_API Optional<String> pdf_text_json(StringView path, size_t max_bytes);
EPOCH_API Optional<PdfExtract> parse_pdf_extract(StringView json);

}
