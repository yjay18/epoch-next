/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class WebContentView;

void open_chat_dock(WebContentView&, StringView context = {}, bool summary = false);
void toggle_chat_dock(WebContentView&);

}
