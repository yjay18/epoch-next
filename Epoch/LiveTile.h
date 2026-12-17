/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Forward.h>
#include <LibGfx/Forward.h>

namespace Ladybird {

class WebContentView;
class RemoteView;

bool show_existing_epoch_tile(WebContentView&);
void pin_epoch_tile(WebContentView&, Gfx::IntSize, JsonObject const&);
bool epoch_tile_visible(RemoteView&);
void epoch_tile_frame_ready(WebContentView&);
void close_epoch_tile(WebContentView&);
u64 epoch_tile_frame_count_for_testing(WebContentView&);

}
