/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonObject.h>

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebUIPages;

void register_compare_page(WebUIPages&);
JsonObject comparison_candidates(BrowserWindow&);
Tab* comparison_tab(BrowserWindow&, JsonObject const&);

}
