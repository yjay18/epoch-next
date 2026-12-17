/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <Epoch/EpochPage.h>
#include <Epoch/PasswordsAuth.h>
#include <Epoch/PasswordsBridge.h>
#include <Epoch/PasswordsPage.h>
#include <UI/Qt/Application.h>

#include <QGuiApplication>
#include <QTimer>

namespace Ladybird {

namespace {

static Optional<u32> s_reveal_timeout_ms_for_testing;

}

class PasswordsPage final : public ThemedPage
    , public Epoch::PasswordsBridge {
public:
    PasswordsPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Epoch::PasswordsBridge(is_private == WebView::IsPrivate::Yes)
    {
    }

    virtual ~PasswordsPage() override
    {
        if (m_auth)
            m_auth->cancel();
        m_auth.clear();
        stop_hide_timers_quiet();
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override
    {
        receive(name, data);
    }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& payload) override { send_message(name, payload); }
    virtual bool is_temporary_profile() const override { return Application::the().profile_is_temporary(); }

    virtual bool unlock_store(StringView slot, bool create) override
    {
        return Epoch::unlock_passwords_store(slot, create);
    }

    virtual void unlock_store_async(StringView slot, bool create, Function<void(bool)> done) override
    {
        Epoch::unlock_passwords_store_async(slot, create, move(done));
    }

    virtual void authenticate_owner(u64, String reason, Function<void(bool)> done) override
    {
        m_auth = Epoch::authenticate_device_owner(reason, move(done));
    }

    virtual void cancel_auth() override
    {
        if (m_auth)
            m_auth->cancel();
        m_auth.clear();
    }

    virtual u32 reveal_timeout_ms() const override
    {
        if (QGuiApplication::platformName() == QStringLiteral("offscreen") && s_reveal_timeout_ms_for_testing.has_value())
            return *s_reveal_timeout_ms_for_testing;
        return 30000;
    }

    virtual void start_hide_timer(String id, u32 ms) override
    {
        if (auto existing = m_timers.take(id); existing.has_value()) {
            (*existing)->stop();
            delete *existing;
        }
        auto* timer = new QTimer;
        timer->setSingleShot(true);
        m_timers.set(id, timer);
        QObject::connect(timer, &QTimer::timeout, timer, [this, id, timer] {
            if (auto entry = m_timers.take(id); entry.has_value() && *entry == timer)
                timer->deleteLater();
            hide_revealed(id);
        });
        timer->start(static_cast<int>(ms));
    }

    virtual void stop_hide_timers() override
    {
        stop_hide_timers_quiet();
    }

    void stop_hide_timers_quiet()
    {
        for (auto& [_, timer] : m_timers) {
            if (timer) {
                timer->stop();
                delete timer;
            }
        }
        m_timers.clear();
    }

    OwnPtr<Epoch::AuthCancellation> m_auth;
    HashMap<String, QTimer*> m_timers;
};

void set_passwords_reveal_timeout_ms_for_testing(Optional<u32> ms)
{
    if (QGuiApplication::platformName() != QStringLiteral("offscreen"))
        return;
    s_reveal_timeout_ms_for_testing = ms;
}

void register_passwords_page(WebUIPages& pages)
{
    pages.register_page("passwords"_string, "Passwords"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<PasswordsPage>(id, is_private);
    });
}

}
