/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>

namespace Ladybird {

class BrowserWindow;
class Tab;
class WebUIPages;

void register_compare_page(WebUIPages&);
enum class IncludeCurrent { No, Yes };
JsonObject comparison_candidates(BrowserWindow&, IncludeCurrent = IncludeCurrent::No);
Tab* comparison_tab(BrowserWindow&, JsonObject const&, IncludeCurrent = IncludeCurrent::No);

}
