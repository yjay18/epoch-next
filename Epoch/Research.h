/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Forward.h>

namespace Ladybird {

class WebUIPages;
class WebContentView;

void register_research_page(WebUIPages&);
void open_epoch_research(WebContentView&, StringView input);

}
