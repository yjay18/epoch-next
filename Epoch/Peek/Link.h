/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Forward.h>
#include <LibWebCommon/UIEvents/KeyCode.h>
#include <LibWebCommon/UIEvents/MouseButton.h>

namespace Epoch::Peek {

bool request(Web::DOM::Document&, Web::DOM::Element const&);

// Only the platform mouse path reaches this point. Page-dispatched
// MouseEvents still follow their own normal activation behaviour.
inline bool wants_preview(Web::DOM::Document& document, Web::DOM::Element const* link, unsigned button, unsigned modifiers)
{
    return link && button == Web::UIEvents::MouseButton::Primary && modifiers == Web::UIEvents::Mod_Shift && request(document, *link);
}

}
