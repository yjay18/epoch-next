/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/Array.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/ScopeGuard.h>
#include <Epoch/PasswordsBridge.h>

using namespace Epoch::TestPage;

namespace {

constexpr Array<u8, 32> test_key()
{
    Array<u8, 32> key {};
    key[5] = 0x5a;
    key[19] = 0xa5;
    key[27] = 0x3c;
    return key;
}

class Fixture final : public Epoch::PasswordsBridge {
public:
    AK_ALLOC_WITH_KMALLOC;

    Fixture(u64 page, bool is_private, bool& temporary, bool& activated, bool& auth_ok, bool& delay_auth, u32& reveal_ms, size_t& unlock_calls, size_t& auth_calls, size_t& cancel_calls, size_t& timer_starts, size_t& send_calls, String& last_timer_id, u32& last_timer_ms, Function<void(bool)>& pending_done)
        : PasswordsBridge(is_private)
        , m_page(page)
        , m_temporary(temporary)
        , m_activated(activated)
        , m_auth_ok(auth_ok)
        , m_delay_auth(delay_auth)
        , m_reveal_ms(reveal_ms)
        , m_unlock_calls(unlock_calls)
        , m_auth_calls(auth_calls)
        , m_cancel_calls(cancel_calls)
        , m_timer_starts(timer_starts)
        , m_send_calls(send_calls)
        , m_last_timer_id(last_timer_id)
        , m_last_timer_ms(last_timer_ms)
        , m_pending_done(pending_done)
    {
    }

    ~Fixture() override
    {
        m_pending_done = nullptr;
    }

private:
    virtual bool take_activation() override
    {
        if (!m_activated)
            return false;
        m_activated = false;
        return true;
    }

    virtual void send(String const& name, JsonValue const& payload) override
    {
        ++m_send_calls;
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }

    virtual bool is_temporary_profile() const override { return m_temporary; }

    virtual bool unlock_store(StringView slot, bool create) override
    {
        ++m_unlock_calls;
        auto key = test_key();
        return Epoch::passwords_unlock(slot, key.span(), create);
    }

    virtual void authenticate_owner(u64, String, Function<void(bool)> done) override
    {
        ++m_auth_calls;
        if (m_delay_auth) {
            m_pending_done = move(done);
            return;
        }
        if (done)
            done(m_auth_ok);
    }

    virtual void cancel_auth() override
    {
        ++m_cancel_calls;
        m_pending_done = nullptr;
    }

    virtual void start_hide_timer(String id, u32 ms) override
    {
        ++m_timer_starts;
        m_last_timer_id = move(id);
        m_last_timer_ms = ms;
    }

    virtual void stop_hide_timers() override
    {
    }

    virtual u32 reveal_timeout_ms() const override { return m_reveal_ms; }

    u64 m_page;
    bool& m_temporary;
    bool& m_activated;
    bool& m_auth_ok;
    bool& m_delay_auth;
    u32& m_reveal_ms;
    size_t& m_unlock_calls;
    size_t& m_auth_calls;
    size_t& m_cancel_calls;
    size_t& m_timer_starts;
    size_t& m_send_calls;
    String& m_last_timer_id;
    u32& m_last_timer_ms;
    Function<void(bool)>& m_pending_done;
};

}

TEST_CASE(passwords_page_reveal_hide_delete_and_access_guards)
{
    Test::HeadlessTestEnvironment environment { "TestEpochPasswords"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    Epoch::init(environment.directory());

    {
        auto status = Epoch::passwords_status();
        EXPECT_EQ(status.get_string("state"sv), "empty"sv);
        auto slot = status.get_string("slot"sv);
        VERIFY(slot.has_value());
        auto key = test_key();
        VERIFY(Epoch::passwords_unlock(*slot, key.span(), true));

        auto s1 = Epoch::passwords_stage_prompt(1, "https://alpha.example.test/signin"sv, "<img onerror=alert(1)>"sv, "fixture-alpha-one"sv.bytes());
        VERIFY(s1.get_string("action"sv) == "save"sv);
        VERIFY(Epoch::passwords_commit(s1.get_string("token"sv).value()).get_bool("ok"sv) == true);

        auto s2 = Epoch::passwords_stage_prompt(1, "https://beta.example.test:8443/login"sv, "bob@example.test"sv, "fixture-beta-two"sv.bytes());
        VERIFY(s2.get_string("action"sv) == "save"sv);
        VERIFY(Epoch::passwords_commit(s2.get_string("token"sv).value()).get_bool("ok"sv) == true);

        auto s3 = Epoch::passwords_stage_prompt(1, "https://never.example.test/auth"sv, "nobody"sv, "unused-never-secret"sv.bytes());
        VERIFY(s3.get_string("action"sv) == "save"sv);
        VERIFY(Epoch::passwords_never(s3.get_string("token"sv).value()).get_bool("ok"sv) == true);
    }

    // Re-initialize core state so vault.dnp starts locked on disk and tests bridge unlock_store.
    Epoch::init(environment.directory());
    EXPECT_EQ(Epoch::passwords_status().get_string("state"sv), "locked"sv);

    OwnPtr<Fixture> session;
    bool is_private = false;
    bool temporary = false;
    bool activated = false;
    bool auth_ok = false;
    bool delay_auth = false;
    u32 reveal_ms = 12000;
    size_t unlock_calls = 0;
    size_t auth_calls = 0;
    size_t cancel_calls = 0;
    size_t timer_starts = 0;
    size_t send_calls = 0;
    String last_timer_id;
    u32 last_timer_ms = 0;
    Function<void(bool)> pending_done;

    WebView::WebUI::add_application_page("passwords"_string, "Passwords"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session) {
                session = make<Fixture>(page, is_private, temporary, activated, auth_ok, delay_auth, reveal_ms, unlock_calls, auth_calls, cancel_calls, timer_starts, send_calls, last_timer_id, last_timer_ms, pending_done);
            }
            session->receive(name, data);
        },
        .on_close = [&](u64) { session.clear(); },
    });
    ScopeGuard cleanup([&] {
        session.clear();
        WebView::ApplicationWebUI::set_callbacks({});
    });

    for (auto method : { "passwords:list"sv, "passwords:reveal"sv, "passwords:delete"sv, "passwords:deleteNever"sv, "passwords:startOver"sv }) {
        EXPECT(!Epoch::answer(method, JsonObject {}).has_value());
        JsonObject request;
        request.set("id"sv, 1);
        request.set("method"sv, MUST(String::from_utf8(method)));
        Optional<JsonValue> reply;
        EXPECT(Epoch::dispatch_page_message("epoch:call"sv, JsonValue { move(request) }, [&](String const&, JsonValue const& msg) { reply = msg; }));
        EXPECT(reply.has_value() && reply->as_object().get_bool("ok"sv) == false);
    }

    auto view = make_view();
    load(*view, "about:passwords"sv);

    run(*view, R"JS(
        await until(() => $("savedList").children.length === 2 && $("neverList").children.length === 1, "initial rows rendered");
        expect(!document.querySelector("img"), "xss username rendered as element");
        const users = [...$("savedList").querySelectorAll(".user")].map(el => el.textContent);
        expect(users.includes("<img onerror=alert(1)>") && users.includes("bob@example.test"), "usernames listed");
        for (const row of $("savedList").children) {
            const secret = row.querySelector(".secret");
            expect(secret.textContent === "••••••••" && !secret.classList.contains("revealed"), "secret initially masked");
        }
        expect($("neverList").querySelector(".host").textContent === "https://never.example.test", "never origin shown");
        for (const method of ["passwords:unknown", "looks:frame", "link:status", "chat:state"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "restricted action leaked " + method);
        }
    )JS"sv);
    EXPECT_EQ(unlock_calls, 1u);

    // Show without user activation is rejected before device auth.
    activated = false;
    run(*view, R"JS(
        const liveBob = () => [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        liveBob().querySelector(".show-btn").click();
        await until(() => !$("status").hidden && $("status").classList.contains("error"), "activation required");
        expect(!liveBob().querySelector(".secret").classList.contains("revealed"), "remained masked without activation");
    )JS"sv);
    EXPECT_EQ(auth_calls, 0u);
    EXPECT_EQ(timer_starts, 0u);

    // Show with activation when owner auth is declined stays masked and starts no timer.
    activated = true;
    auth_ok = false;
    run(*view, R"JS(
        const liveBob = () => [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        liveBob().querySelector(".show-btn").click();
        await until(() => $("status").textContent.includes("cancelled"), "auth cancelled status");
        expect(liveBob().querySelector(".secret").textContent === "••••••••" && !liveBob().querySelector(".secret").classList.contains("revealed"), "masked after auth failure");
    )JS"sv);
    EXPECT_EQ(auth_calls, 1u);
    EXPECT_EQ(timer_starts, 0u);

    // Delayed auth: hide timer must NOT start until device auth completes.
    activated = true;
    delay_auth = true;
    reveal_ms = 12345;
    run(*view, R"JS(
        const liveBob = () => [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        liveBob().querySelector(".show-btn").click();
        await until(() => liveBob()?.querySelector(".show-btn")?.disabled, "show button waiting on auth");
    )JS"sv);
    EXPECT_EQ(auth_calls, 2u);
    VERIFY(pending_done);
    EXPECT_EQ(timer_starts, 0u);

    {
        auto done = move(pending_done);
        done(true);
    }
    EXPECT_EQ(timer_starts, 1u);
    EXPECT_EQ(last_timer_ms, 12345u);
    VERIFY(!last_timer_id.is_empty());

    run(*view, R"JS(
        const liveBob = () => [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        await until(() => liveBob()?.querySelector(".secret")?.classList.contains("revealed"), "secret revealed");
        expect(liveBob().querySelector(".secret").textContent === "fixture-beta-two", "revealed value mismatch");
        expect(liveBob().querySelector(".show-btn").textContent === "Hide", "hide button shown");
    )JS"sv);

    // Firing timeout event hides revealed password in DOM.
    session->hide_revealed(last_timer_id);
    run(*view, R"JS(
        const liveBob = () => [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        await until(() => {
            const row = liveBob();
            return row && !row.querySelector(".secret").classList.contains("revealed");
        }, "auto-hidden after timeout");
        expect(liveBob().querySelector(".secret").textContent === "••••••••", "remasked text");
    )JS"sv);

    // Delete login and remove never-list row (with activation).
    activated = true;
    run(*view, R"JS(
        const bobRow = [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        bobRow.querySelector(".delete-btn").click();
        const armed = [...$("savedList").children].find(r => r.querySelector(".user").textContent === "bob@example.test");
        expect($("savedList").children.length === 2 && armed.querySelector(".delete-btn").textContent === "Confirm delete", "first click only arms delete");
        armed.querySelector(".delete-btn").click();
        await until(() => $("savedList").children.length === 1, "login deleted");
    )JS"sv);
    activated = true;
    run(*view, R"JS(
        $("neverList").querySelector(".remove-never-btn").click();
        await until(() => $("neverSection").hidden && $("neverList").children.length === 0, "never row deleted");
    )JS"sv);
    EXPECT_EQ(Epoch::passwords_list().get_array("logins"sv)->size(), 1u);
    EXPECT_EQ(Epoch::passwords_list().get_array("never"sv)->size(), 0u);

    // Destroy bridge cleanly while delayed auth callback is still pending.
    activated = true;
    delay_auth = true;
    run(*view, R"JS(
        $("savedList").querySelector(".show-btn").click();
        await until(() => $("savedList").querySelector(".show-btn").disabled, "pending auth before close");
    )JS"sv);
    VERIFY(pending_done);
    auto stale_done = move(pending_done);
    auto sends_before_destroy = send_calls;
    load(*view, "about:blank"sv);
    EXPECT(!session);
    stale_done(true);
    EXPECT_EQ(send_calls, sends_before_destroy);

    // Temporary profile and private window refusals.
    temporary = true;
    delay_auth = false;
    load(*view, "about:passwords"sv);
    run(*view, R"JS(
        await until(() => !$("status").hidden && $("status").classList.contains("error"), "temporary refusal shown");
        expect($("status").textContent.includes("temporary") && $("savedSection").hidden && $("neverSection").hidden, "temporary profile blocked");
    )JS"sv);

    load(*view, "about:blank"sv);
    temporary = false;
    is_private = true;
    load(*view, "about:passwords"sv);
    run(*view, R"JS(
        await until(() => !$("status").hidden && $("status").classList.contains("error"), "private refusal shown");
        expect($("status").textContent.includes("private") && $("savedSection").hidden && $("neverSection").hidden, "private window blocked");
    )JS"sv);

    // A saved-passwords file this Mac can't read offers Start over, which keeps the old file aside.
    load(*view, "about:blank"sv);
    is_private = false;
    Epoch::init(environment.directory());
    auto vault_path = LexicalPath::join(environment.directory(), "passwords"sv, "vault.dnp"sv).string();
    {
        auto file = MUST(Core::File::open(vault_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
        MUST(file->write_until_depleted("damaged"sv.bytes()));
    }
    EXPECT_EQ(Epoch::passwords_status().get_string("state"sv), "corrupt"sv);
    activated = false;
    load(*view, "about:passwords"sv);
    run(*view, R"JS(
        await until(() => !$("startOver").hidden && $("status").classList.contains("error"), "start over offered");
        expect($("status").textContent === "Saved passwords could not be read", "unreadable message");
        $("startOver").click();
        expect($("startOver").textContent === "Confirm start over", "first click only arms start over");
    )JS"sv);
    EXPECT_EQ(Epoch::passwords_status().get_string("state"sv), "corrupt"sv);
    activated = true;
    run(*view, R"JS(
        $("startOver").click();
        await until(() => $("startOver").hidden && $("status").textContent === "No saved passwords" && !$("status").classList.contains("error"), "started over");
    )JS"sv);
    EXPECT_EQ(Epoch::passwords_status().get_string("state"sv), "empty"sv);
    EXPECT(!FileSystem::exists(vault_path));
    EXPECT(FileSystem::exists(ByteString::formatted("{}.bad", vault_path)));
}
