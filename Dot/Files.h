/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class WebUIPages;
class WebContentView;
void register_files_page(WebUIPages&);
void open_dot_lab(WebContentView&, StringView input);

}
