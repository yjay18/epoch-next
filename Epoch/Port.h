/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Span.h>
#include <AK/StringView.h>

namespace Epoch {

// Run in the main app, before the Hub selects or creates a persistent profile.
bool prepare_profile(Span<StringView> arguments);

}

#ifdef __OBJC__
#    import <Foundation/Foundation.h>
#    import <Security/Security.h>

namespace Epoch::Port {

enum class Result { Ready, Running, Permission, Failed };

// Tests supply an in-memory implementation of all three operations.
struct Keychain {
    decltype(&SecItemCopyMatching) find;
    decltype(&SecItemAdd) add;
    decltype(&SecItemDelete) remove;
};

Result migrate(NSString* data_root, NSString* config_root, Keychain const&, bool (*legacy_app_running)());

}
#endif
