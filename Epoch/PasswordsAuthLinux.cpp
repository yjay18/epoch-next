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
#include <QMetaObject>
#include <memory>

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

class LinuxAuthCancellation final : public AuthCancellation {
public:
    struct SharedState {
        bool cancelled { false };
        Function<void(bool)> done;
    };

    explicit LinuxAuthCancellation(std::shared_ptr<SharedState> state)
        : m_state(move(state))
    {
    }

    virtual ~LinuxAuthCancellation() override
    {
        if (m_state) {
            m_state->cancelled = true;
            m_state->done = nullptr;
        }
    }

    virtual void cancel() override
    {
        if (!m_state)
            return;
        m_state->cancelled = true;
        m_state->done = nullptr;
    }

private:
    std::shared_ptr<SharedState> m_state;
};

} // namespace

bool unlock_passwords_store(StringView slot, bool create)
{
    if (!is_offscreen_test() || !test_key_store_hook())
        return false;
    auto key = test_key_store_hook()(MUST(String::from_utf8(slot)), create);
    if (!key.has_value())
        return false;
    ScopeGuard wipe = [&] { secure_zero(key->data(), key->size()); };
    return passwords_unlock(slot, key->bytes(), create);
}

bool ensure_passwords_unlocked(bool create)
{
    if (!is_offscreen_test())
        return false;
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
    return unlock_passwords_store(*slot, state == "empty"sv && create);
}

void unlock_passwords_store_async(StringView slot, bool create, Function<void(bool)> done)
{
    if (is_offscreen_test()) {
        bool unlocked = unlock_passwords_store(slot, create);
        if (done)
            done(unlocked);
        return;
    }
    auto slot_string = String::from_utf8(slot);
    if (slot_string.is_error()) {
        if (done)
            done(false);
        return;
    }
    Keychain::unlock_passwords_async(slot_string.release_value(), create, move(done));
}

void ensure_passwords_unlocked_async(bool create, Function<void(bool)> done)
{
    auto complete = std::make_shared<Function<void(bool)>>(move(done));
    auto finish = [complete](bool ok) {
        if (*complete)
            (*complete)(ok);
    };

    auto status = passwords_status();
    auto state = status.get_string("state"sv).value_or(String {});
    if (state == "unlocked"sv) {
        finish(true);
        return;
    }
    if (state == "empty"sv && !create) {
        finish(true);
        return;
    }
    if (state == "corrupt"sv) {
        finish(false);
        return;
    }
    auto slot = status.get_string("slot"sv);
    if (!slot.has_value() || slot->is_empty()) {
        finish(false);
        return;
    }
    bool need_create = state == "empty"sv && create;
    unlock_passwords_store_async(*slot, need_create, [complete](bool ok) {
        if (*complete)
            (*complete)(ok);
    });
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
                QMetaObject::invokeMethod(
                    app,
                    [cb] {
                        if (*cb)
                            (*cb)(false);
                    },
                    Qt::QueuedConnection);
            } else {
                done(false);
            }
        }
        return {};
    }

    // Linux has no standard "confirm it's you" prompt, so reveal proceeds asynchronously
    // while PasswordsBridge keeps user-activation checks and the auto-hide timeout.
    auto state = std::make_shared<LinuxAuthCancellation::SharedState>();
    state->done = move(done);
    if (auto* app = QCoreApplication::instance()) {
        QMetaObject::invokeMethod(
            app,
            [state] {
                if (!state->cancelled && state->done) {
                    auto cb = move(state->done);
                    cb(true);
                }
            },
            Qt::QueuedConnection);
    } else if (state->done) {
        auto cb = move(state->done);
        cb(true);
    }
    return make<LinuxAuthCancellation>(move(state));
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
