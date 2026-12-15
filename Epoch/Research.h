/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once
#include <AK/Forward.h>

namespace Ladybird {

class WebUIPages;
class WebContentView;

void register_research_page(WebUIPages&);
void open_epoch_research(WebContentView&, StringView input);

}
