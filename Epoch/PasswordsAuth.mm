/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Memory.h>
#include <AK/NeverDestroyed.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>
#include <Epoch/PasswordsAuth.h>

#include <QCoreApplication>
#include <QGuiApplication>
#include <memory>

#import <Foundation/Foundation.h>
#import <LocalAuthentication/LocalAuthentication.h>

namespace Epoch {
namespace {

bool is_offscreen_test()
{
    return !QCoreApplication::instance() || QGuiApplication::platformName() == QStringLiteral("offscreen");
}

PasswordKeyStoreHook& test_key_store_hook()
{
    static NeverDestroyed<PasswordKeyStoreHook> hook;
    return *hook;
}

DeviceAuthHook& test_device_auth_hook()
{
    static NeverDestroyed<DeviceAuthHook> hook;
    return *hook;
}

class MacAuthCancellation final : public AuthCancellation {
public:
    struct SharedState {
        bool cancelled { false };
        LAContext* context { nil };
        Function<void(bool)> done;
    };

    explicit MacAuthCancellation(std::shared_ptr<SharedState> state)
        : m_state(move(state))
    {
    }

    virtual ~MacAuthCancellation() override
    {
        cancel();
    }

    virtual void cancel() override
    {
        if (!m_state)
            return;
        m_state->cancelled = true;
        m_state->done = nullptr;
        if (m_state->context) {
            [m_state->context invalidate];
            m_state->context = nil;
        }
    }

private:
    std::shared_ptr<SharedState> m_state;
};

}

bool unlock_passwords_store(StringView slot, bool create)
{
    if (is_offscreen_test()) {
        if (!test_key_store_hook())
            return false;
        auto key = test_key_store_hook()(MUST(String::from_utf8(slot)), create);
        if (!key.has_value())
            return false;
        ScopeGuard wipe = [&] { secure_zero(key->data(), key->size()); };
        return passwords_unlock(slot, key->bytes(), create);
    }
    return Keychain::unlock_passwords(slot, create);
}

bool ensure_passwords_unlocked(bool create)
{
    auto status = passwords_status();
    auto state = status.get_string("state"sv).value_or(String {});
    if (state == "unlocked"sv)
        return true;
    if (state == "empty"sv && !create)
        return true;
    if (state == "corrupt"sv)
        return false;
    auto slot = status.get_string("slot"sv);
    if (!slot.has_value() || slot->is_empty())
        return false;
    bool need_create = state == "empty"sv && create;
    return unlock_passwords_store(*slot, need_create);
}

void unlock_passwords_store_async(StringView slot, bool create, Function<void(bool)> done)
{
    bool unlocked = unlock_passwords_store(slot, create);
    if (done)
        done(unlocked);
}

void ensure_passwords_unlocked_async(bool create, Function<void(bool)> done)
{
    bool unlocked = ensure_passwords_unlocked(create);
    if (done)
        done(unlocked);
}

bool has_password_key_store_for_testing()
{
    return is_offscreen_test() && static_cast<bool>(test_key_store_hook());
}

OwnPtr<AuthCancellation> authenticate_device_owner(String const& reason, Function<void(bool)> done)
{
    if (is_offscreen_test()) {
        if (test_device_auth_hook())
            return test_device_auth_hook()(reason, move(done));
        if (done) {
            if (auto* app = QCoreApplication::instance()) {
                auto cb = std::make_shared<Function<void(bool)>>(move(done));
                QMetaObject::invokeMethod(app, [cb] {
                    if (*cb)
                        (*cb)(false);
                }, Qt::QueuedConnection);
            } else {
                done(false);
            }
        }
        return {};
    }

    @autoreleasepool {
        auto state = std::make_shared<MacAuthCancellation::SharedState>();
        state->context = [[LAContext alloc] init];
        state->done = move(done);

        NSError* error = nil;
        if (!state->context || ![state->context canEvaluatePolicy:LAPolicyDeviceOwnerAuthentication error:&error]) {
            if (auto* app = QCoreApplication::instance(); app && state->done) {
                QMetaObject::invokeMethod(app, [state] {
                    if (!state->cancelled && state->done) {
                        auto cb = move(state->done);
                        cb(false);
                    }
                }, Qt::QueuedConnection);
            } else if (state->done) {
                auto cb = move(state->done);
                cb(false);
            }
            return make<MacAuthCancellation>(move(state));
        }

        auto view = reason.bytes_as_string_view();
        NSString* ns_reason = [[NSString alloc] initWithBytes:view.characters_without_null_termination() length:view.length() encoding:NSUTF8StringEncoding];
        if (!ns_reason)
            ns_reason = @"Authenticate to show saved password";

        [state->context evaluatePolicy:LAPolicyDeviceOwnerAuthentication localizedReason:ns_reason reply:^(BOOL success, NSError*) {
            if (auto* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(app, [state, ok = (success == YES)] {
                    if (state->cancelled)
                        return;
                    state->context = nil;
                    if (state->done) {
                        auto cb = move(state->done);
                        cb(ok);
                    }
                }, Qt::QueuedConnection);
            } else {
                state->context = nil;
                state->done = nullptr;
            }
        }];
        return make<MacAuthCancellation>(move(state));
    }
}

void set_password_key_store_for_testing(PasswordKeyStoreHook hook)
{
    if (!is_offscreen_test())
        return;
    test_key_store_hook() = move(hook);
}

void set_device_auth_for_testing(DeviceAuthHook hook)
{
    if (!is_offscreen_test())
        return;
    test_device_auth_hook() = move(hook);
}

}
