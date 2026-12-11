/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Array.h>
#include <AK/ByteString.h>
#include <AK/Span.h>
#include <Dot/Core/Export.h>

namespace Dot {

// A playback callback writes to a fixed-size buffer. The control thread
// analyzes its own copy, outside the audio lock. Only levels cross IPC.
class DOT_API PlaybackWindow {
public:
    void append(ReadonlySpan<float>, u32 channels);
    ByteString levels(u32 sample_rate) const;

private:
    Array<float, 2048> m_ring {};
    size_t m_cursor { 0 };
};

}
