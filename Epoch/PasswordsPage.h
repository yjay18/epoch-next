/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Types.h>

namespace Ladybird {

class WebUIPages;
void register_passwords_page(WebUIPages&);
void set_passwords_reveal_timeout_ms_for_testing(Optional<u32>);

}
