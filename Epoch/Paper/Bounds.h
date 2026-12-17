/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibGfx/Size.h>

namespace Epoch::Paper {

// Enforce on both sides of the renderer boundary before allocating or
// consuming pixel memory. Divide to avoid overflowing an untrusted product.
inline bool valid_size(Gfx::IntSize size)
{
    return size.width() > 0 && size.width() <= 16384 && size.height() > 0 && size.height() <= 65536
        && size.height() <= (24 * 1024 * 1024) / size.width();
}

}
