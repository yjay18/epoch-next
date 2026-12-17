/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

namespace Ladybird {

class WebContentView;

void show_epoch_inspector(WebContentView&, StringView tool);

}
