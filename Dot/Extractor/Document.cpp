/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/ByteString.h>
#include <AK/StringBuilder.h>
#include <Dot/Extractor/Document.h>
#include <DotExtractorFFI.h>

namespace Dot {

void extract_document(ByteString const& source, StringBuilder& output)
{
    ExtractorFFI::dot_extract_html(source.bytes().data(), source.length(), &output, [](void* context, u8 const* data, size_t size) {
        static_cast<StringBuilder*>(context)->append(StringView { ReadonlyBytes { data, size } });
    });
}

}
