/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Forward.h>
#include <LibGfx/Forward.h>

namespace Ladybird {

class WebContentView;
class RemoteView;

bool show_existing_dot_tile(WebContentView&);
void pin_dot_tile(WebContentView&, Gfx::IntSize, JsonObject const&);
bool dot_tile_visible(RemoteView&);
void dot_tile_frame_ready(WebContentView&);
void close_dot_tile(WebContentView&);
u64 dot_tile_frame_count_for_testing(WebContentView&);

}
