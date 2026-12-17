/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/Types.h>

class QDialog;

namespace Ladybird {

// Only the native dialog knows the tab list, document titles and picker ticket.
QDialog* create_chat_source_picker(u64 page, u64 owner);
JsonObject take_chat_source_preview(QDialog&);

}
