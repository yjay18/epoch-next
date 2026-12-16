/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/String.h>
#include <AK/Optional.h>
#include <AK/StringView.h>

namespace Epoch::Keychain {

#if defined(AK_OS_MACOS)
u64 unlock_recall(StringView slot, bool create, u64 owner);
bool unlock_memories(StringView slot, bool create, u64 owner);
bool unlock_passwords(StringView slot, bool create);
Optional<ByteString> read(StringView account);
bool save(StringView account, ReadonlyBytes secret);
bool remove(StringView account);
// Reads another app's generic password (any account) by service, off the UI
// thread: macOS may ask the owner first. Answers on the UI thread, at most 4096 bytes.
void read_other(String const& service, Function<void(Optional<ByteBuffer>)>);
#else
inline u64 unlock_recall(StringView, bool, u64) { return 0; }
inline bool unlock_memories(StringView, bool, u64) { return false; }
inline bool unlock_passwords(StringView, bool) { return false; }
// Never fall back to a file when the OS credential store isn't available.
inline Optional<ByteString> read(StringView) { return {}; }
inline bool save(StringView, ReadonlyBytes) { return false; }
inline bool remove(StringView) { return false; }
inline void read_other(String const&, Function<void(Optional<ByteBuffer>)> done) { done({}); }
#endif

}
