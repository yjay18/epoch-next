/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/StringView.h>

namespace Ladybird {

class Tab;
class WebContentView;

void show_epoch_recall(WebContentView&, StringView input = {});
void epoch_recall_tab_changed(Tab&);

namespace Recall {

using Reply = Function<void(JsonObject const&)>;
void poll(u64 ticket, Reply);
void submit(JsonObject, Reply = {});
void watch(bool enabled);

}

}
