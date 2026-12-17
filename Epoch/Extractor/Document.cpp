/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/StringBuilder.h>
#include <Epoch/Extractor/Document.h>
#include <EpochExtractorFFI.h>

namespace Epoch {

void locate_highlights(StringView source, StringBuilder& output)
{
    ExtractorFFI::epoch_locate_highlights(source.bytes().data(), source.length(), &output, [](void* context, u8 const* data, size_t size) {
        static_cast<StringBuilder*>(context)->append(StringView { ReadonlyBytes { data, size } });
    });
}

void project_watch(StringView source, StringBuilder& output)
{
    ExtractorFFI::epoch_watch_projection(source.bytes().data(), source.length(), &output, [](void* context, u8 const* data, size_t size) {
        static_cast<StringBuilder*>(context)->append(StringView { ReadonlyBytes { data, size } });
    });
}

void extract_document(ByteString const& source, StringBuilder& output)
{
    ExtractorFFI::epoch_extract_html(source.bytes().data(), source.length(), &output, [](void* context, u8 const* data, size_t size) {
        static_cast<StringBuilder*>(context)->append(StringView { ReadonlyBytes { data, size } });
    });
}

}
