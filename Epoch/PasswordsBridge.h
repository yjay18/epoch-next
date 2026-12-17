/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Epoch.h>
#include <memory>

namespace Epoch {

// Scoped to the Passwords document (`about:passwords`).
// Private windows, temporary profiles, and page scripts cannot reach these actions.
class PasswordsBridge {
public:
    explicit PasswordsBridge(bool is_private);
    virtual ~PasswordsBridge();
    void receive(StringView, JsonValue const&);
    void hide_revealed(String const& id);

protected:
    virtual bool take_activation() = 0;
    virtual void send(String const&, JsonValue const&) = 0;
    virtual bool is_temporary_profile() const { return false; }
    virtual bool unlock_store(StringView slot, bool create) = 0;
    virtual void unlock_store_async(StringView slot, bool create, Function<void(bool)> done) { done(unlock_store(slot, create)); }
    virtual void authenticate_owner(u64 generation, String reason, Function<void(bool)> done) = 0;
    virtual void cancel_auth() { }
    virtual void start_hide_timer(String id, u32 ms) = 0;
    virtual void stop_hide_timers() { }
    virtual u32 reveal_timeout_ms() const { return 30000; }

private:
    bool m_private;
    u64 m_token { 0 };
    u64 m_auth_generation { 0 };
    std::shared_ptr<bool> m_alive { std::make_shared<bool>(true) };
};

}
