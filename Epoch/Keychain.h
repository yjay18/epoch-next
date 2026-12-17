/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>

namespace Epoch::Keychain {

#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
bool is_available();

void unlock_recall_async(String const& slot, bool create, u64 owner, Function<void(u64)> done);
void unlock_memories_async(String const& slot, bool create, u64 owner, Function<void(bool)> done);
void unlock_passwords_async(String const& slot, bool create, Function<void(bool)> done);
void read_async(String const& account, Function<void(Optional<ByteString>)> done);
void save_async(String const& account, ByteBuffer secret, Function<void(bool)> done);
void remove_async(String const& account, Function<void(bool)> done);
// Reads another app's generic password (any account) by service, off the UI
// thread: macOS may ask the owner first. Answers on the UI thread, at most 4096 bytes.
void read_other(String const& service, Function<void(Optional<ByteBuffer>)>);
#else
inline bool is_available() { return false; }
inline void unlock_recall_async(String const&, bool, u64, Function<void(u64)> done)
{
    if (done)
        done(0);
}
inline void unlock_memories_async(String const&, bool, u64, Function<void(bool)> done)
{
    if (done)
        done(false);
}
inline void unlock_passwords_async(String const&, bool, Function<void(bool)> done)
{
    if (done)
        done(false);
}
// Never fall back to a file when the OS credential store isn't available.
inline void read_async(String const&, Function<void(Optional<ByteString>)> done)
{
    if (done)
        done({});
}
inline void save_async(String const&, ByteBuffer, Function<void(bool)> done)
{
    if (done)
        done(false);
}
inline void remove_async(String const&, Function<void(bool)> done)
{
    if (done)
        done(false);
}
inline void read_other(String const&, Function<void(Optional<ByteBuffer>)> done)
{
    if (done)
        done({});
}
#endif

#if defined(AK_OS_MACOS)
u64 unlock_recall(StringView slot, bool create, u64 owner);
bool unlock_memories(StringView slot, bool create, u64 owner);
bool unlock_passwords(StringView slot, bool create);
Optional<ByteString> read(StringView account);
bool save(StringView account, ReadonlyBytes secret);
bool remove(StringView account);
#else
inline u64 unlock_recall(StringView, bool, u64) { return 0; }
inline bool unlock_memories(StringView, bool, u64) { return false; }
inline bool unlock_passwords(StringView, bool) { return false; }
inline Optional<ByteString> read(StringView) { return {}; }
inline bool save(StringView, ReadonlyBytes) { return false; }
inline bool remove(StringView) { return false; }
#endif

}
