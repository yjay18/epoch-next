/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/StringView.h>

namespace Dot::Keychain {

#if defined(AK_OS_MACOS)
u64 unlock_recall(StringView slot, bool create, u64 owner);
bool unlock_memories(StringView slot, bool create, u64 owner);
Optional<ByteString> read(StringView account);
bool save(StringView account, ReadonlyBytes secret);
bool remove(StringView account);
#else
inline u64 unlock_recall(StringView, bool, u64) { return 0; }
inline bool unlock_memories(StringView, bool, u64) { return false; }
// Never fall back to a file when the OS credential store isn't available.
inline Optional<ByteString> read(StringView) { return {}; }
inline bool save(StringView, ReadonlyBytes) { return false; }
inline bool remove(StringView) { return false; }
#endif

}
