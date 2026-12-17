/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <AK/StringView.h>

namespace Epoch {

class AuthCancellation {
    AK_ALLOC_WITH_KMALLOC;

public:
    virtual ~AuthCancellation() = default;
    virtual void cancel() = 0;
};

using PasswordKeyStoreHook = Function<Optional<ByteBuffer>(String const& slot, bool create)>;
using DeviceAuthHook = Function<OwnPtr<AuthCancellation>(String const& reason, Function<void(bool)> done)>;

#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
bool unlock_passwords_store(StringView slot, bool create);
bool ensure_passwords_unlocked(bool create);
void unlock_passwords_store_async(StringView slot, bool create, Function<void(bool)> done);
void ensure_passwords_unlocked_async(bool create, Function<void(bool)> done);
bool has_password_key_store_for_testing();
OwnPtr<AuthCancellation> authenticate_device_owner(String const& reason, Function<void(bool)> done);
void set_password_key_store_for_testing(PasswordKeyStoreHook);
void set_device_auth_for_testing(DeviceAuthHook);
#else
inline bool unlock_passwords_store(StringView, bool) { return false; }
inline bool ensure_passwords_unlocked(bool) { return false; }
inline void unlock_passwords_store_async(StringView, bool, Function<void(bool)> done)
{
    if (done)
        done(false);
}
inline void ensure_passwords_unlocked_async(bool, Function<void(bool)> done)
{
    if (done)
        done(false);
}
inline bool has_password_key_store_for_testing() { return false; }
inline OwnPtr<AuthCancellation> authenticate_device_owner(String const&, Function<void(bool)> done)
{
    if (done)
        done(false);
    return {};
}
inline void set_password_key_store_for_testing(PasswordKeyStoreHook) { }
inline void set_device_auth_for_testing(DeviceAuthHook) { }
#endif

}
