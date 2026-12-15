/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibCompositing/Types.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/HTML/CrossProcessId.h>

namespace Epoch::Paper {

WEB_API void render_document(Web::Page&, Web::HTML::CrossProcessId, String const& address, Compositing::ScreenshotRequestId);

}
