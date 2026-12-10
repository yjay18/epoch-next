/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>

namespace Dot {

// What Dot's Rust core answers the message `name` from one of Dot's pages with, if it knows the message.
Optional<String> answer(StringView name);

}
