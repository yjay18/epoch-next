/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class WebUIPages;
class WebContentView;
void register_files_page(WebUIPages&);
void open_epoch_lab(WebContentView&, StringView input);

}
