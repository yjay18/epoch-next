/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/StringView.h>

namespace Dot::Keychain {

#if defined(AK_OS_MACOS)
Optional<ByteString> read(StringView account);
bool save(StringView account, ReadonlyBytes secret);
bool remove(StringView account);
#else
// Never fall back to a file when the OS credential store isn't available.
inline Optional<ByteString> read(StringView) { return {}; }
inline bool save(StringView, ReadonlyBytes) { return false; }
inline bool remove(StringView) { return false; }
#endif

}
