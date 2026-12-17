/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <Epoch/ChatPdf.h>

namespace Epoch {

Optional<PdfExtract> extract_pdf_text(StringView path, size_t max_bytes)
{
    return extract_pdf_text_portable(path, max_bytes);
}

}
