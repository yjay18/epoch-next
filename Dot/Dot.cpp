/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Dot.h>
#include <DotCoreFFI.h>

namespace Dot {

Optional<String> answer(StringView name)
{
    Optional<String> answer;
    auto reply = [](void* context, u8 const* text, size_t length) {
        *static_cast<Optional<String>*>(context) = String::from_utf8_with_replacement_character(ReadonlyBytes { text, length });
    };
    if (!FFI::dot_core_answer(name.bytes().data(), name.length(), &answer, reply))
        return {};
    return answer;
}

}
