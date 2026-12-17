/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Ghost/View.h>
#include <Epoch/Logins.h>
#include <Epoch/PasswordsAuth.h>
#include <Epoch/PasswordsPage.h>
#include <Epoch/Presentation.h>
#include <LibCore/Directory.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibCore/Promise.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#if defined(AK_OS_MACOS)
#    include <CommonCrypto/CommonCrypto.h>
#endif
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QShortcut>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace Ladybird {
namespace {

constexpr auto pass_one = "epoch-alpha-fixture-01"sv;
constexpr auto pass_two = "epoch-alpha-fixture-02"sv;

#if defined(AK_OS_MACOS)
QByteArray seal_companion_vault(QByteArray const& secret, QByteArray const& plain)
{
    u8 key[16];
    VERIFY(CCKeyDerivationPBKDF(kCCPBKDF2, secret.constData(), secret.size(), reinterpret_cast<u8 const*>("saltysalt"), 9, kCCPRFHmacAlgSHA1, 1003, key, sizeof(key)) == kCCSuccess);
    QByteArray iv(16, ' ');
    QByteArray sealed(plain.size() + 16, 0);
    size_t written = 0;
    VERIFY(CCCrypt(kCCEncrypt, kCCAlgorithmAES128, kCCOptionPKCS7Padding, key, sizeof(key), iv.constData(), plain.constData(), plain.size(), sealed.data(), sealed.size(), &written) == kCCSuccess);
    sealed.truncate(written);
    return "v10" + sealed;
}
#endif

ByteString sign_in_html(StringView heading, StringView form_attrs, StringView submit_script)
{
    // Button #s uses fixed vertical bounds relative to the centered 340x320 card (top: 150px, bottom inset: 24px, height: 40px)
    // so WindowTest::click({ view.width() / 2.0, 426.0 }) submits deterministically across fonts and DPI settings.
    return ByteString::formatted(R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<title>Sign in</title>
<style>
  * {{ box-sizing: border-box; }}
  body {{ margin: 0; min-height: 100vh; background: #f4f2ec; color: #22211e; font: 14px/1.5 system-ui, sans-serif; }}
  .card {{ position: fixed; left: 50%; margin-left: -170px; top: 150px; width: 340px; height: 320px; padding: 26px 24px; border-radius: 14px; background: #fffefb; border: 1px solid #e2dfd7; }}
  h1 {{ margin: 0 0 6px; font-size: 18px; font-weight: 600; }}
  p {{ margin: 0 0 16px; color: #66635b; font-size: 13px; }}
  label {{ display: block; margin-bottom: 12px; font-size: 12.5px; font-weight: 500; }}
  input {{ display: block; width: 100%; margin-top: 5px; padding: 8px 11px; border: 1px solid #d4d1c9; border-radius: 8px; font: inherit; background: #fff; color: #22211e; }}
  button#s {{ position: absolute; left: 24px; right: 24px; bottom: 24px; height: 40px; border: 0; border-radius: 8px; background: #d94815; color: #fff; font: inherit; font-weight: 600; cursor: pointer; }}
</style>
</head>
<body>
  <main class="card">
    <h1>{}</h1>
    <p>Enter your account credentials to continue.</p>
    <form id="f" {}>
      <label>Email<input id="u" name="username" type="email" autocomplete="username"></label>
      <label>Password<input id="p" name="password" type="password" autocomplete="current-password"></label>
      <button id="s" type="submit">Sign in</button>
    </form>
  </main>
  <script>
    const cases = {{
      save1: ["ada@example.test", "epoch-alpha-fixture-01"],
      same1: ["ada@example.test", "epoch-alpha-fixture-01"],
      update1: ["ada@example.test", "epoch-alpha-fixture-02"],
      grace: ["grace@example.test", "grace-temp-fixture"],
      siteb1: ["claire@example.test", "claire-fixture-secret"],
      siteb2: ["claire@example.test", "claire-fixture-secret"],
      priv: ["priv@example.test", "private-fixture-secret"],
      pres1: ["pres@example.test", "pres-fixture-secret"],
      pres2: ["pres2@example.test", "pres-fixture-secret-2"],
      ghost: ["ghost@example.test", "ghost-fixture-secret"],
      agent: ["agent@example.test", "agent-fixture-secret"],
      auto: ["auto@example.test", "auto-fixture-secret"]
    }};
    const key = new URLSearchParams(location.search).get("case");
    if (key && cases[key]) {{
      document.getElementById("u").value = cases[key][0];
      document.getElementById("p").value = cases[key][1];
    }}
    {}
    addEventListener("load", () => {{ document.title = "Ready"; }});
  </script>
</body>
</html>)HTML",
        heading, form_attrs, submit_script);
}

QFrame* visible_prompt(BrowserWindow& window)
{
    auto* card = window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt"));
    return card && card->isVisible() ? card : nullptr;
}

QMenu* find_login_menu()
{
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* menu = qobject_cast<QMenu*>(widget);
        if (menu && menu->isVisible() && menu->objectName() == QStringLiteral("epochLoginMenu"))
            return menu;
    }
    return nullptr;
}

ByteString read_page_text(WebContentView& view)
{
    WindowTest::click(view, { 24., 80. });
    WindowTest::settle(40);
    view.select_all();
    WindowTest::settle(60);
    Optional<ByteString> text;
    view.selected_text()->when_resolved([&](auto& value) { text = value; });
    WindowTest::until("page selection text"sv, [&] { return text.has_value(); });
    return text.release_value();
}

void send_key(WebContentView& view, Qt::Key key, QString const& text = {})
{
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
    view.keyPressEvent(&down);
    view.keyReleaseEvent(&up);
}

class DelayedFakeAuth final : public Epoch::AuthCancellation {
public:
    explicit DelayedFakeAuth(std::shared_ptr<bool> alive)
        : m_alive(move(alive))
    {
    }

    virtual void cancel() override
    {
        if (m_alive)
            *m_alive = false;
    }

private:
    std::shared_ptr<bool> m_alive;
};

} // namespace

void check_passwords()
{
    using namespace WindowTest;
    alarm(88);

    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    VERIFY(QDir(scratch.path()).mkpath("profile/config"));
    auto profile_path = QDir(scratch.path()).absoluteFilePath("profile").toUtf8();
    {
        auto settings = WebView::Settings::create(ak_byte_string_from_qbytearray(profile_path + "/config/Settings.json"));
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
    }

    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, profile_path.data(), nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--profile-path"sv, { profile_path.data(), static_cast<size_t>(profile_path.size()) } };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 3, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(!app->profile_is_temporary());

    HashMap<String, ByteBuffer> fake_keychain;
    Epoch::set_password_key_store_for_testing([&](String const& slot, bool create) -> Optional<ByteBuffer> {
        if (auto found = fake_keychain.get(slot); found.has_value())
            return MUST(ByteBuffer::copy(found->bytes()));
        if (!create)
            return {};
        auto key = MUST(ByteBuffer::create_uninitialized(32));
        fill_with_random(key.bytes());
        fake_keychain.set(slot, MUST(ByteBuffer::copy(key.bytes())));
        return key;
    });

    bool fake_auth_ok = false;
    int fake_auth_delay_ms = 0;
    size_t fake_auth_calls = 0;
    Epoch::set_device_auth_for_testing([&](String const&, Function<void(bool)> done) -> OwnPtr<Epoch::AuthCancellation> {
        ++fake_auth_calls;
        auto alive = std::make_shared<bool>(true);
        bool result = fake_auth_ok;
        auto cb = std::make_shared<Function<void(bool)>>(move(done));
        QTimer::singleShot(fake_auth_delay_ms, [alive, result, cb] {
            if (!*alive || !*cb)
                return;
            (*cb)(result);
        });
        return make<DelayedFakeAuth>(move(alive));
    });

    ScopeGuard reset_seams([] {
        Epoch::set_password_key_store_for_testing({});
        Epoch::set_device_auth_for_testing({});
        Ladybird::set_password_prompt_timeout_ms_for_testing({});
        Ladybird::set_passwords_reveal_timeout_ms_for_testing({});
        qunsetenv("EPOCH_IMPORT_FROM");
        qunsetenv("EPOCH_LINK_SECRET");
    });

    LocalPages site_a([&](StringView path) -> ByteString {
        if (path.starts_with("/signin"sv)) {
            return sign_in_html("Harbour Cloud"sv, "novalidate"sv,
                "document.getElementById('f').addEventListener('submit', e => { e.preventDefault(); document.title = 'Submitted'; });"sv);
        }
        if (path.starts_with("/auto-signin"sv)) {
            return sign_in_html("Harbour Cloud"sv, "novalidate"sv,
                "document.getElementById('f').addEventListener('submit', e => { e.preventDefault(); document.title = 'Submitted'; });"
                "addEventListener('load', () => setTimeout(() => document.getElementById('f').requestSubmit(), 50));"sv);
        }
        if (path.starts_with("/nav-signin"sv))
            return sign_in_html("Harbour Cloud"sv, "action='/done' method='get'"sv, ""sv);
        if (path.starts_with("/done"sv))
            return ByteString { "<!doctype html><title>Done</title><p>Signed in</p>"sv };
        if (path == "/iframe"sv) {
            return ByteString { R"HTML(<!doctype html><title>Ready</title>
<iframe id="frame" style="position:fixed;left:0;top:0;width:300px;height:120px;border:0" srcdoc="<!doctype html><form id=ifrm onsubmit='event.preventDefault();parent.postMessage(&quot;sub&quot;,&quot;*&quot;)'><input id=iu name=user value='frame@example.test'><input id=ip name=pass type=password value='frame-fixture-secret'><button id=is type=submit style='position:fixed;left:0;top:0;width:200px;height:60px'>Go</button></form>"></iframe>
<script>addEventListener('message', e => { if (e.data === 'sub') document.title = 'Subframe submitted'; });</script>)HTML"sv };
        }
        if (path == "/fill"sv) {
            return sign_in_html("Harbour Cloud"sv, "novalidate"sv,
                R"JS(
                    const events = new Set();
                    for (const kind of ['input', 'change']) {
                        document.addEventListener(kind, e => {
                            if (e.bubbles && (kind !== 'input' || e.composed))
                                events.add(kind + ':' + e.target.id);
                            if (document.getElementById('u').value === 'ada@example.test'
                                && document.getElementById('p').value === 'epoch-alpha-fixture-02'
                                && events.has('input:u') && events.has('change:u')
                                && events.has('input:p') && events.has('change:p')) {
                                document.title = 'FilledMatch';
                            }
                        }, true);
                    }
                )JS"sv);
        }
        if (path == "/script-check"sv) {
            return ByteString { R"HTML(<!doctype html><script>document.title = (typeof window.epoch === 'undefined') ? 'NoBridge' : 'HasBridge';</script>)HTML"sv };
        }
        return ByteString { "<!doctype html><title>Not found</title>"sv };
    });

    LocalPages site_b([&](StringView path) -> ByteString {
        if (path.starts_with("/signin"sv)) {
            return sign_in_html("Beacon Notes"sv, "novalidate"sv,
                "document.getElementById('f').addEventListener('submit', e => { e.preventDefault(); document.title = 'Submitted'; });"sv);
        }
        return ByteString { "<!doctype html><title>Not found</title>"sv };
    });

    auto& window = app->new_window({ site_a.url("/signin?case=save1"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.resize(1120, 760);
    window.show();
    app->set_active_window(window);

    auto navigate_and_submit = [&](BrowserWindow& target, URL::URL const& url, StringView expected_title = "Submitted"sv) {
        target.current_tab()->navigate(url);
        until("page ready for submit"sv, [&] { return target.view().url() == url && target.view().title() == "Ready"sv && !target.view().is_loading(); });
        click(target.view(), { target.view().width() / 2.0, 426.0 });
        until("form submission title"sv, [&] { return target.view().title() == expected_title; });
    };

    // 1. Save prompt on /signin (verifies page_context::classify does not block saving), screenshot, file permissions, no plaintext on disk.
    dbgln("Passwords: save prompt on /signin");
    until("signin page loaded"sv, [&] { return window.view().title() == "Ready"sv && !window.view().is_loading(); });
    click(window.view(), { window.view().width() / 2.0, 426.0 });
    until("first form submitted"sv, [&] { return window.view().title() == "Submitted"sv; });

    QFrame* prompt = nullptr;
    until("save prompt shown"sv, [&] {
        prompt = visible_prompt(window);
        return prompt != nullptr;
    });
    auto* prompt_title = prompt->findChild<QLabel*>(QStringLiteral("epochPasswordPromptTitle"));
    auto* prompt_user = prompt->findChild<QLabel*>(QStringLiteral("epochPasswordPromptUser"));
    auto* save_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordSaveButton"));
    auto* not_now_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNotNowButton"));
    auto* never_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNeverButton"));
    VERIFY(prompt_title && prompt_user && save_btn && not_now_btn && never_btn);
    EXPECT(prompt_title->text().startsWith(QStringLiteral("Save password for")));
    EXPECT_EQ(prompt_user->text(), QStringLiteral("ada@example.test"));
    EXPECT_EQ(save_btn->text(), QStringLiteral("Save password"));
    EXPECT_EQ(not_now_btn->text(), QStringLiteral("Not now"));
    EXPECT_EQ(never_btn->text(), QStringLiteral("Never for this site"));

    settle(120);
    save_test_window(window, QStringLiteral("passwords-save-prompt"));

    save_btn->click();
    until("save prompt closed after save"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });

    auto vault_path = LexicalPath::join(ak_byte_string_from_qbytearray(profile_path), "data"sv, "passwords"sv, "vault.dnp"sv).string();
    VERIFY(FileSystem::exists(vault_path));
    struct stat vault_stat {};
    VERIFY(::stat(vault_path.characters(), &vault_stat) == 0);
    EXPECT_EQ(static_cast<unsigned>(vault_stat.st_mode & 0777), 0600u);
    {
        auto raw = MUST(MUST(Core::File::open(vault_path, Core::File::OpenMode::Read))->read_until_eof());
        StringView raw_view { raw.bytes() };
        EXPECT(raw_view.starts_with("DNP1"sv));
        EXPECT(!raw_view.contains(pass_one));
        EXPECT(!raw_view.contains("ada@example.test"sv));
    }

    // 2. Resubmitting identical credentials suppresses the prompt.
    dbgln("Passwords: identical resubmit suppressed");
    navigate_and_submit(window, site_a.url("/signin?case=same1"sv));
    settle(280);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);

    // 3. Resubmitting a different password shows Update password prompt (without Never button) + screenshot.
    dbgln("Passwords: update prompt");
    navigate_and_submit(window, site_a.url("/signin?case=update1"sv));
    until("update prompt shown"sv, [&] {
        prompt = visible_prompt(window);
        return prompt != nullptr;
    });
    prompt_title = prompt->findChild<QLabel*>(QStringLiteral("epochPasswordPromptTitle"));
    save_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordSaveButton"));
    not_now_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNotNowButton"));
    never_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNeverButton"));
    VERIFY(prompt_title && save_btn && not_now_btn);
    EXPECT(!never_btn);
    EXPECT(prompt_title->text().startsWith(QStringLiteral("Update password for")));
    EXPECT_EQ(save_btn->text(), QStringLiteral("Update password"));

    settle(120);
    save_test_window(window, QStringLiteral("passwords-update-prompt"));

    save_btn->click();
    until("update prompt closed"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });

    // 4. Normal form navigation (plan_form_navigation), Not now, timeout, and Never for this site.
    dbgln("Passwords: navigation submit, Not now, timeout, and Never for this site");
    navigate_and_submit(window, site_a.url("/nav-signin?case=grace"sv), "Done"sv);
    until("prompt on navigation submit"sv, [&] {
        prompt = visible_prompt(window);
        return prompt != nullptr;
    });
    not_now_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNotNowButton"));
    VERIFY(not_now_btn);
    not_now_btn->click();
    until("prompt closed after Not now"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });
    EXPECT_EQ(Epoch::passwords_list().get_array("logins"sv)->size(), 1u);

    Ladybird::set_password_prompt_timeout_ms_for_testing(220);
    navigate_and_submit(window, site_a.url("/signin?case=grace"sv));
    until("prompt shown before timeout"sv, [&] { return visible_prompt(window) != nullptr; });
    until("prompt auto-dismissed after timeout"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });
    Ladybird::set_password_prompt_timeout_ms_for_testing(60000);
    EXPECT_EQ(Epoch::passwords_list().get_array("logins"sv)->size(), 1u);

    navigate_and_submit(window, site_b.url("/signin?case=siteb1"sv));
    until("prompt shown on site_b"sv, [&] {
        prompt = visible_prompt(window);
        return prompt != nullptr;
    });
    never_btn = prompt->findChild<QPushButton*>(QStringLiteral("epochPasswordNeverButton"));
    VERIFY(never_btn);
    never_btn->click();
    until("prompt closed after Never"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });
    EXPECT_EQ(Epoch::passwords_list().get_array("never"sv)->size(), 1u);

    navigate_and_submit(window, site_b.url("/signin?case=siteb2"sv));
    settle(280);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);

    // 4b. A page submitting script-set values without the owner touching it gets no prompt.
    dbgln("Passwords: self-submitting page gets no prompt");
    {
        auto auto_url = site_a.url("/auto-signin?case=auto"sv);
        window.current_tab()->navigate(auto_url);
        until("self-submitted"sv, [&] { return window.view().url() == auto_url && window.view().title() == "Submitted"sv; });
        settle(280);
        EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);
    }

    // 5. Refusals: private window, presentation mode, subframe, data: URL, Ghost view, agent-controlled tab.
    dbgln("Passwords: refusals (private, presentation, subframe, data URL, ghost, agent)");
    {
        auto& private_win = app->new_window({ site_a.url("/signin?case=priv"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
        private_win.setAttribute(Qt::WA_DontShowOnScreen);
        private_win.resize(1120, 760);
        private_win.show();
        app->set_active_window(private_win);
        until("private signin ready"sv, [&] { return private_win.view().title() == "Ready"sv && !private_win.view().is_loading(); });
        click(private_win.view(), { private_win.view().width() / 2.0, 426.0 });
        until("private form submitted"sv, [&] { return private_win.view().title() == "Submitted"sv; });
        settle(280);
        EXPECT(private_win.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);

        // /passwords command and tools menu stay refused/hidden in private windows.
        EXPECT(handle_epoch_command(private_win.view(), "/passwords"sv));
        EXPECT_EQ(private_win.tab_count(), 1);
        EXPECT(private_win.view().url() != URL::URL::about("passwords"sv));
        for (auto* menu : private_win.findChildren<QMenu*>())
            EXPECT(menu->title() != QStringLiteral("Epoch Next tools"));

        // Direct navigation to about:passwords in a private window refuses via PasswordsBridge.
        private_win.current_tab()->navigate(URL::URL::about("passwords"sv));
        until("private about:passwords loaded"sv, [&] { return private_win.view().url() == URL::URL::about("passwords"sv) && !private_win.view().is_loading(); });
        until("private about:passwords refusal text"sv, [&] {
            return read_page_text(private_win.view()).contains("private"sv);
        });

        delete &private_win;
        settle(100);
        app->set_active_window(window);
    }

    {
        QMenu* regular_tools = nullptr;
        for (auto* menu : window.findChildren<QMenu*>()) {
            if (menu->title() == QStringLiteral("Epoch Next tools")) {
                regular_tools = menu;
                break;
            }
        }
        VERIFY(regular_tools);
        emit regular_tools->aboutToShow();
        bool has_passwords_action = false;
        for (auto* action : regular_tools->actions()) {
            if (action->toolTip() == QStringLiteral("/passwords"))
                has_passwords_action = true;
        }
        EXPECT(has_passwords_action);
    }

    // Presentation mode closes active prompt and blocks new prompts.
    navigate_and_submit(window, site_a.url("/signin?case=pres1"sv));
    until("prompt shown before presentation"sv, [&] { return visible_prompt(window) != nullptr; });
    toggle_epoch_presentation(window);
    until("presentation active"sv, [&] { return epoch_presenting(window.view()); });
    until("prompt dismissed on presentation"sv, [&] { return window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr; });
    click(window.view(), { window.view().width() / 2.0, 426.0 });
    settle(260);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);
    toggle_epoch_presentation(window);
    until("presentation ended"sv, [&] { return !epoch_presenting(window.view()); });

    // Subframe submission is ignored.
    auto iframe_url = site_a.url("/iframe"sv);
    window.current_tab()->navigate(iframe_url);
    until("iframe fixture ready"sv, [&] { return window.view().url() == iframe_url && window.view().title() == "Ready"sv && !window.view().is_loading(); });
    click(window.view(), { 60., 30. });
    until("subframe submitted"sv, [&] { return window.view().title() == "Subframe submitted"sv; });
    settle(260);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);

    // data: page submission is ignored.
    auto data_url = URL::Parser::basic_parse(
        "data:text/html,<!doctype html><title>Ready</title><form id=df onsubmit='event.preventDefault();document.title=\"DataSubmitted\"'><input id=du name=u value='data@example.test'><input id=dp type=password value='data-fixture-secret'><button id=ds type=submit style='position:fixed;left:0;top:0;width:200px;height:60px'>Go</button></form>"sv)
                        .value();
    window.current_tab()->navigate(data_url);
    until("data URL ready"sv, [&] { return window.view().url() == data_url && window.view().title() == "Ready"sv && !window.view().is_loading(); });
    click(window.view(), { 60., 30. });
    until("data URL submitted"sv, [&] { return window.view().title() == "DataSubmitted"sv; });
    settle(260);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);

    // Ghost task view submission is ignored.
    {
        QDialog host(&window);
        host.setAttribute(Qt::WA_DontShowOnScreen);
        host.resize(900, 640);
        auto* ghost = Ghost::create_view(host);
        VERIFY(ghost);
        ghost->resize(host.size());
        ghost->show();
        host.show();
        auto ghost_url = site_a.url("/signin?case=ghost"sv);
        ghost->load(ghost_url);
        until("ghost loaded"sv, [&] { return ghost->url() == ghost_url && ghost->title() == "Ready"sv && !ghost->is_loading(); });
        click(*ghost, { ghost->width() / 2.0, 426.0 });
        until("ghost submitted"sv, [&] { return ghost->title() == "Submitted"sv; });
        settle(260);
        EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);
        EXPECT(host.findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);
        delete ghost;
        settle(80);
    }

    // Agent-controlled tab refuses both password capture and login: page-tool fill.
    {
        Optional<bool> agent_on;
        window.view().request_epoch_page_tool("agent:control:on"_string)
            ->when_resolved([&](auto const&) { agent_on = true; })
            .when_rejected([&](Error const&) { agent_on = false; });
        until("agent control on"sv, [&] { return agent_on.has_value(); });
        VERIFY(*agent_on);
    }
    navigate_and_submit(window, site_a.url("/signin?case=agent"sv));
    settle(260);
    EXPECT(window.view().findChild<QFrame*>(QStringLiteral("epochPasswordPrompt")) == nullptr);
    {
        Optional<bool> rejected;
        window.view().request_epoch_page_tool(R"(login:{"username":"ada@example.test","password":"ignored"})"_string)
            ->when_resolved([&](auto const&) { rejected = false; })
            .when_rejected([&](Error const&) { rejected = true; });
        until("agent login tool rejected"sv, [&] { return rejected.has_value(); });
        EXPECT(*rejected);
    }
    {
        Optional<bool> agent_off;
        window.view().request_epoch_page_tool("agent:control:off"_string)
            ->when_resolved([&](auto const&) { agent_off = true; })
            .when_rejected([&](Error const&) { agent_off = false; });
        until("agent control off"sv, [&] { return agent_off.has_value(); });
        VERIFY(*agent_off);
    }

    // 6. Unified /fill & Cmd+\ menu listing Epoch Next + Epoch Browser logins, screenshot, and login: fill.
    dbgln("Passwords: unified fill menu and login fill");
    auto fill_page_url = site_a.url("/fill"sv);
    window.current_tab()->navigate(fill_page_url);
    until("fill page ready"sv, [&] { return window.view().url() == fill_page_url && window.view().title() == "Ready"sv && !window.view().is_loading(); });

#if defined(AK_OS_MACOS)
    QTemporaryDir companion_dir;
    VERIFY(companion_dir.isValid());
    {
        auto root = ak_string_from_qstring(companion_dir.path());
        auto profiles_dir = LexicalPath::join(root, "Profiles"sv, "abcd1234"sv).string();
        MUST(Core::Directory::create(profiles_dir, Core::Directory::CreateDirectories::Yes));
        auto write_companion = [&](StringView rel, ReadonlyBytes bytes) {
            auto f = MUST(Core::File::open(LexicalPath::join(root, rel).string(), Core::File::OpenMode::Write));
            MUST(f->write_until_depleted(bytes));
        };
        write_companion("profiles.json"sv, R"({"v":1,"last":"abcd1234","locks":[]})"sv.bytes());
        write_companion("Profiles/abcd1234/profile.json"sv, R"({"name":"Work"})"sv.bytes());

        auto fill_url = site_a.url("/fill"sv);
        auto origin = MUST(String::formatted("http://127.0.0.1:{}", fill_url.port_or_default()));
        JsonObject companion_entry;
        companion_entry.set("id"sv, "00112233445566aa"_string);
        companion_entry.set("site"sv, "127.0.0.1"_string);
        companion_entry.set("origin"sv, origin);
        companion_entry.set("username"sv, "companion@example.test"_string);
        companion_entry.set("password"sv, "companion-fixture-secret"_string);
        companion_entry.set("at"sv, 1700000000000LL);
        JsonArray entries;
        entries.must_append(move(companion_entry));
        JsonObject vault_json;
        vault_json.set("v"sv, 1);
        vault_json.set("logins"sv, move(entries));
        vault_json.set("grants"sv, JsonObject {});
        auto plain = qbytearray_from_ak_string(vault_json.serialized());
        auto sealed = seal_companion_vault("fixture-companion-secret", plain);
        write_companion("Profiles/abcd1234/vault.bin"sv, { reinterpret_cast<u8 const*>(sealed.constData()), static_cast<size_t>(sealed.size()) });

        qputenv("EPOCH_IMPORT_FROM", companion_dir.path().toUtf8());
        qputenv("EPOCH_LINK_SECRET", "fixture-companion-secret");

        Epoch::KeychainReader forbidden = [](String const&, Function<void(Optional<ByteBuffer>)>) { VERIFY_NOT_REACHED(); };
        JsonObject enable_data;
        enable_data.set("profile"sv, "abcd1234"_string);
        auto enabled = Epoch::link_page_call("link:enable"sv, enable_data,
            Epoch::LinkCaller { .settings_page = true, .activated = true, .temporary = false }, forbidden);
        EXPECT_EQ(enabled.get_bool("on"sv), true);
        EXPECT_EQ(enabled.get_bool("unlocked"sv), true);
    }
#endif

    VERIFY(handle_epoch_command(window.view(), "/fill"sv));
    QMenu* menu = nullptr;
    until("unified login menu visible"sv, [&] {
        menu = find_login_menu();
        return menu != nullptr;
    });
    QAction* ada_action = nullptr;
    QAction* companion_action = nullptr;
    bool has_companion_section = false;
    for (auto* action : menu->actions()) {
        if (action->isSeparator()) {
            if (action->text() == QStringLiteral("Epoch Browser"))
                has_companion_section = true;
            continue;
        }
        if (action->text() == QStringLiteral("ada@example.test"))
            ada_action = action;
        else if (action->text() == QStringLiteral("companion@example.test"))
            companion_action = action;
    }
    VERIFY(ada_action);
#if defined(AK_OS_MACOS)
    VERIFY(companion_action && has_companion_section);
#endif

    settle(120);
    save_test_window(window, QStringLiteral("passwords-fill-menu"));

    ada_action->trigger();
    menu->close();
    until("login menu closed"sv, [&] { return find_login_menu() == nullptr; });
    until("fill verification title"sv, [&] { return window.view().title() == "FilledMatch"sv; });

    // Also verify Cmd+\ / Ctrl+\ shortcut opens the same unified menu.
    auto* shortcut = window.findChild<QShortcut*>(QStringLiteral("epochLoginShortcut"));
    VERIFY(shortcut);
    emit shortcut->activated();
    until("shortcut opened login menu"sv, [&] {
        menu = find_login_menu();
        return menu != nullptr;
    });
    menu->close();
    until("shortcut menu closed"sv, [&] { return find_login_menu() == nullptr; });

#if defined(AK_OS_MACOS)
    {
        Epoch::KeychainReader forbidden = [](String const&, Function<void(Optional<ByteBuffer>)>) { VERIFY_NOT_REACHED(); };
        (void)Epoch::link_page_call("link:disable"sv, JsonObject {},
            Epoch::LinkCaller { .settings_page = true, .activated = false, .temporary = false }, forbidden);
        qunsetenv("EPOCH_IMPORT_FROM");
        qunsetenv("EPOCH_LINK_SECRET");
    }
#endif

    // 7. /passwords (about:passwords): masked list + screenshot, fake auth fail/delayed reveal + auto-hide, delete, page script refusal.
    dbgln("Passwords: /passwords page, fake device-owner auth, auto-hide, delete, and page-script block");
    VERIFY(handle_epoch_command(window.view(), "/passwords"sv));
    until("about:passwords opened"sv, [&] {
        return window.view().url() == URL::URL::about("passwords"sv) && !window.view().is_loading();
    });

    auto site_b_origin = MUST(String::formatted("http://127.0.0.1:{}", site_b.url("/signin"sv).port_or_default()));
    until("about:passwords rows rendered"sv, [&] {
        auto text = read_page_text(window.view());
        return text.contains("ada@example.test"sv) && text.contains("••••••••"sv) && text.contains(site_b_origin.bytes_as_string_view());
    });
    click(window.view(), { 24., 80. });
    settle(140);
    save_test_window(window, QStringLiteral("passwords-page"));

    // Keyboard tabbing activates Show/Delete/Remove buttons with genuine user activation.
    auto activate_control = [&](int tabs_from_top) {
        click(window.view(), { 24., 80. });
        settle(40);
        for (int i = 0; i < tabs_from_top; ++i) {
            send_key(window.view(), Qt::Key_Tab);
            settle(25);
        }
        send_key(window.view(), Qt::Key_Return, QStringLiteral("\r"));
    };

    // Auth denial keeps secret masked.
    fake_auth_ok = false;
    fake_auth_delay_ms = 0;
    size_t auth_calls_before = fake_auth_calls;
    activate_control(2); // #query -> Show
    until("fake auth denied invoked"sv, [&] { return fake_auth_calls == auth_calls_before + 1; });
    until("denial status rendered without revealing secret"sv, [&] {
        auto text = read_page_text(window.view());
        return text.contains("cancelled"sv) && text.contains("••••••••"sv) && !text.contains(pass_two);
    });

    // Delayed fake auth + short reveal timeout: reveals after auth completes, then auto-hides.
    fake_auth_ok = true;
    fake_auth_delay_ms = 180;
    Ladybird::set_passwords_reveal_timeout_ms_for_testing(900);
    activate_control(2); // #query -> Show
    until("secret revealed after delayed auth"sv, [&] {
        return read_page_text(window.view()).contains(pass_two);
    });
    until("secret auto-hidden after timeout"sv, [&] {
        auto text = read_page_text(window.view());
        return text.contains("••••••••"sv) && !text.contains(pass_two);
    },
        5000);

    // Delete saved login (#query -> Show -> Delete = 3 Tabs) and Remove never-list row (#query -> Remove = 2 Tabs).
    activate_control(3);
    settle(200); // The first press only arms Confirm delete.
    EXPECT_EQ(Epoch::passwords_list().get_array("logins"sv)->size(), 1u);
    activate_control(3);
    until("saved login deleted from vault"sv, [&] {
        return Epoch::passwords_list().get_array("logins"sv)->size() == 0;
    });
    settle(80);
    activate_control(2);
    until("never entry deleted from vault"sv, [&] {
        return Epoch::passwords_list().get_array("never"sv)->size() == 0;
    });
    until("empty state shown"sv, [&] {
        return read_page_text(window.view()).contains("No saved passwords"sv);
    });

    // Reopen about:passwords to confirm persistence of deletions.
    window.current_tab()->navigate(URL::URL::about("blank"sv));
    until("blank loaded"sv, [&] { return window.view().url() == URL::URL::about("blank"sv) && !window.view().is_loading(); });
    window.current_tab()->navigate(URL::URL::about("passwords"sv));
    until("about:passwords reloaded"sv, [&] { return window.view().url() == URL::URL::about("passwords"sv) && !window.view().is_loading(); });
    until("reloaded empty state"sv, [&] {
        return read_page_text(window.view()).contains("No saved passwords"sv);
    });

    // Regular web pages never get the epoch bridge.
    auto check_url = site_a.url("/script-check"sv);
    window.current_tab()->navigate(check_url);
    until("page script lacks epoch bridge"sv, [&] {
        return window.view().url() == check_url && (window.view().title() == "NoBridge"sv || window.view().title() == "HasBridge"sv);
    });
    EXPECT_EQ(window.view().title(), "NoBridge"sv);

    delete &window;
    settle(100);
}

} // namespace Ladybird
