/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Array.h>
#include <AK/ByteString.h>
#include <AK/Span.h>
#include <Dot/Core/Export.h>

namespace Dot {

// Per playback group. A suspended stream starts at the selected level, while
// a change during playback is smoothed in the mixer with no new allocation.
struct DOT_API PlaybackGain {
    float current { 1 };
    u8 percent { 100 };
    void set(u8 target, bool playing);
    void apply(Span<float> samples, u32 channels, u32 rate);
};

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
