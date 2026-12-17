/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QStringList>

namespace Ladybird {

class WebUIPages;
class WebContentView;

QStringList epoch_temporary_arguments();
void open_epoch_temporary_window(WebContentView&);
void register_epoch_temporary_page(WebUIPages&);

}
