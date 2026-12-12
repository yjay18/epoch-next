/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <LibGfx/ShareableBitmap.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/HTML/CrossProcessId.h>

namespace Dot::Paper {

WEB_API void render_document(Web::Page&, Web::HTML::CrossProcessId, String const& address, Function<void(Optional<Gfx::ShareableBitmap>)>);

}
