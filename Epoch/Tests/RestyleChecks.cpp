/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <LibCore/EventLoop.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Popover.h>
#include <UI/Qt/SiteSettingsPopover.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QDirIterator>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPointer>
#include <QPushButton>
#include <QTemporaryDir>
#include <QWidget>

#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

namespace Ladybird {
namespace {

class OllamaFixture {
public:
    explicit OllamaFixture()
    {
        m_listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        VERIFY(m_listen_fd >= 0);
        int one = 1;
        ::setsockopt(m_listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        sockaddr_in addr {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        VERIFY(::bind(m_listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
        socklen_t len = sizeof(addr);
        VERIFY(::getsockname(m_listen_fd, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
        m_port = ntohs(addr.sin_port);
        VERIFY(::listen(m_listen_fd, 16) == 0);
        m_thread = std::thread([this] { serve(); });
    }

    ~OllamaFixture()
    {
        m_stop.store(true);
        if (m_listen_fd >= 0)
            ::close(m_listen_fd);
        if (m_thread.joinable())
            m_thread.join();
    }

    u16 port() const { return m_port; }

    void push_sse(ByteString sse)
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back(move(sse));
    }

    static ByteString sse_text(StringView text)
    {
        JsonObject delta;
        delta.set("content"sv, text);
        JsonObject choice;
        choice.set("delta"sv, move(delta));
        choice.set("finish_reason"sv, "stop"sv);
        JsonArray choices;
        choices.must_append(move(choice));
        JsonObject ev;
        ev.set("choices"sv, move(choices));
        return ByteString::formatted("data: {}\n\ndata: {{\"usage\":{{\"prompt_tokens\":10,\"completion_tokens\":5}}}}\n\ndata: [DONE]\n\n", ev.serialized());
    }

    size_t request_count()
    {
        std::lock_guard lock(m_mutex);
        return m_requests.size();
    }

    ByteString request_at(size_t index)
    {
        std::lock_guard lock(m_mutex);
        VERIFY(index < m_requests.size());
        return m_requests[index];
    }

private:
    static Optional<size_t> parse_content_length(StringView headers)
    {
        for (auto line : headers.split_view('\n')) {
            auto trimmed = line.trim_whitespace();
            if (trimmed.length() > 15 && trimmed.substring_view(0, 15).equals_ignoring_ascii_case("content-length:"sv))
                return trimmed.substring_view(15).trim_whitespace().to_number<size_t>();
        }
        return {};
    }

    void serve()
    {
        while (!m_stop.load()) {
            pollfd pfd { m_listen_fd, POLLIN, 0 };
            if (::poll(&pfd, 1, 40) <= 0)
                continue;
            int client = ::accept(m_listen_fd, nullptr, nullptr);
            if (client < 0)
                continue;
            ByteBuffer raw;
            char buf[8192];
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!m_stop.load() && std::chrono::steady_clock::now() < deadline) {
                pollfd cpfd { client, POLLIN, 0 };
                if (::poll(&cpfd, 1, 25) <= 0)
                    continue;
                ssize_t n = ::recv(client, buf, sizeof(buf), 0);
                if (n <= 0)
                    break;
                raw.append(ReadonlyBytes { reinterpret_cast<u8 const*>(buf), static_cast<size_t>(n) });
                auto view = StringView { raw.bytes() };
                if (auto header_end = view.find("\r\n\r\n"sv); header_end.has_value()) {
                    size_t body_offset = *header_end + 4;
                    size_t content_len = parse_content_length(view.substring_view(0, *header_end)).value_or(0);
                    if (raw.size() >= body_offset + content_len)
                        break;
                }
            }
            ByteString body;
            auto view = StringView { raw.bytes() };
            if (auto header_end = view.find("\r\n\r\n"sv); header_end.has_value())
                body = ByteString(view.substring_view(*header_end + 4));
            ByteString sse;
            {
                std::lock_guard lock(m_mutex);
                m_requests.append(body);
                if (!m_queue.empty()) {
                    sse = move(m_queue.front());
                    m_queue.pop_front();
                }
            }
            if (sse.is_empty())
                sse = "data: {\"choices\":[{\"delta\":{\"content\":\"body { color: #222222; }\"}}]}\n\ndata: [DONE]\n\n";
            auto resp = ByteString::formatted(
                "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                sse.length(), sse);
            size_t sent = 0;
            while (sent < resp.length()) {
                ssize_t n = ::send(client, resp.characters() + sent, resp.length() - sent, 0);
                if (n <= 0)
                    break;
                sent += static_cast<size_t>(n);
            }
            ::close(client);
        }
    }

    int m_listen_fd { -1 };
    u16 m_port { 0 };
    std::atomic<bool> m_stop { false };
    std::thread m_thread;
    std::mutex m_mutex;
    std::deque<ByteString> m_queue;
    Vector<ByteString> m_requests;
};

ByteString read_panel_text(WebContentView& panel)
{
    WindowTest::click(panel, { 24., 80. });
    WindowTest::settle(40);
    panel.select_all();
    WindowTest::settle(60);
    Optional<ByteString> text;
    panel.selected_text()->when_resolved([&](auto& value) { text = value; });
    WindowTest::until("panel selection"sv, [&] { return text.has_value(); });
    return text.release_value();
}

void clear_panel_selection(WebContentView& panel)
{
    WindowTest::click(panel, { 24., 80. });
    WindowTest::settle(50);
}

void send_chat_question(WebContentView& panel, QString const& text)
{
    panel.setFocus();
    WindowTest::click(panel, { panel.width() * .52, panel.height() - 116. });
    WindowTest::settle(80);
    for (QChar ch : text) {
        QKeyEvent down(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
        QKeyEvent up(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch));
        QApplication::sendEvent(&panel, &down);
        QApplication::sendEvent(&panel, &up);
    }
    WindowTest::settle(50);
    QKeyEvent ret_down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
    QKeyEvent ret_up(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier, "\r");
    QApplication::sendEvent(&panel, &ret_down);
    QApplication::sendEvent(&panel, &ret_up);
}

size_t count_occurrences(StringView haystack, StringView needle)
{
    size_t count = 0;
    size_t offset = 0;
    while (true) {
        auto pos = haystack.find(needle, offset);
        if (!pos.has_value())
            break;
        ++count;
        offset = *pos + needle.length();
    }
    return count;
}

void wait_until_panel_contains(WebContentView& panel, StringView needle, StringView stage)
{
    WindowTest::until(stage, [&] {
        return read_panel_text(panel).contains(needle);
    });
}

void click_draft_button(WebContentView& panel, double x_from_right, StringView expected_text, StringView stage)
{
    bool done = false;
    for (double y = 160.; y <= panel.height() - 155.; y += 20.) {
        WindowTest::click(panel, { panel.width() - x_from_right, y });
        WindowTest::settle(45);
        if (read_panel_text(panel).contains(expected_text)) {
            done = true;
            break;
        }
    }
    if (!done)
        warnln("Timed out clicking draft button for {}", stage);
    VERIFY(done);
}

void wait_body_bg(WebContentView& view, StringView expected, StringView stage)
{
    auto needle = QStringLiteral("bg:") + QString::fromUtf8(expected.characters_without_null_termination(), expected.length());
    WindowTest::until(stage, [&] {
        return qstring_from_utf16_string(view.title()) == needle;
    });
}

constexpr StringView COLOR_WATCH_SCRIPT = "<script>setInterval(()=>{const t='bg:'+getComputedStyle(document.body).backgroundColor;if(document.title!==t)document.title=t;},40);</script>"sv;

}

void check_restyle()
{
    using namespace WindowTest;
    alarm(88);
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    VERIFY(QDir(scratch.path()).mkpath("profile/config"));
    auto profile_path = QDir(scratch.path()).absoluteFilePath("profile").toUtf8();
    {
        auto settings = WebView::Settings::create(ak_byte_string_from_qbytearray(profile_path + "/config/Settings.json"));
        MUST(settings.complete_first_run());
        settings.set_background_networking_enabled(false);
    }

    OllamaFixture ollama;
    qputenv("EPOCH_TEST_OLLAMA_PORT", QByteArray::number(ollama.port()));

    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, profile_path.data(), nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--profile-path"sv, { profile_path.data(), static_cast<size_t>(profile_path.size()) } };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 3, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(!app->profile_is_temporary());

    LocalPages site_b([](StringView) {
        return ByteString::formatted(
            "<!doctype html><link rel=icon href=data:,><title>Cross origin</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main><h1>Other Origin</h1><p>Separate site stays untouched.</p></main>{}",
            COLOR_WATCH_SCRIPT);
    });
    LocalPages site_a([](StringView path) -> ByteString {
        if (path == "/second"sv)
            return ByteString::formatted(
                "<!doctype html><link rel=icon href=data:,><title>Harbour Second</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main><h1>Second Page</h1><p>Same origin keeps saved look.</p></main>{}",
                COLOR_WATCH_SCRIPT);
        if (path == "/login-field"sv)
            return ByteString::formatted(
                "<!doctype html><link rel=icon href=data:,><title>Member Portal</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main><form><label>Password <input type=\"password\" name=\"pw\"></label></form></main>{}",
                COLOR_WATCH_SCRIPT);
        if (path == "/dynamic-field"sv)
            return ByteString::formatted(
                "<!doctype html><link rel=icon href=data:,><title>Live Form</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main id=\"host\"><button id=\"addpw\" style=\"position:fixed;top:0;left:0;width:160px;height:60px\" onclick=\"document.getElementById('host').innerHTML+='<input type=password name=pw>'\">Add password</button><p>Starts clear before secret input appears.</p></main>{}",
                COLOR_WATCH_SCRIPT);
        if (path == "/frame-field"sv)
            return ByteString::formatted(
                "<!doctype html><link rel=icon href=data:,><title>Help Desk</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main><p>Sign in below.</p><iframe src=\"/pw-inner\" title=\"Help\"></iframe></main>{}",
                COLOR_WATCH_SCRIPT);
        if (path == "/pw-inner"sv)
            return "<!doctype html><title>Inner</title><form><input type=\"password\" name=\"pw\"></form>";
        if (path == "/shop-frame"sv)
            return ByteString::formatted(
                "<!doctype html><link rel=icon href=data:,><title>Basket</title><style>body{{background:#fafafa;color:#222;margin:24px;font-family:system-ui}}</style><main><p>Pay below.</p><iframe src=\"/second\" title=\"Secure card payment input frame\" allow=\"payment\"></iframe></main>{}",
                COLOR_WATCH_SCRIPT);
        return ByteString::formatted(R"html(<!doctype html><link rel=icon href=data:,><title>Harbour Dispatch</title>
<style>body{{background:#fafafa;color:#222;margin:28px;font-family:system-ui;font-size:16px}} main{{max-width:680px}} .card{{padding:18px;border:1px solid #ddd;border-radius:10px}}</style>
<main id="hero" class="card" role="main">
  <h1 id="headline">Harbour Dispatch</h1>
  <p>TOP_SECRET_PAGE_BODY_TEXT should stay out of prompts.</p>
  <input name="secret_note" value="SECRET_FORM_VALUE_XYZ">
  <a href="http://127.0.0.1:9999/secret-link-target?token=abc">Hidden link</a>
</main>{})html",
            COLOR_WATCH_SCRIPT);
    });

    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);

    auto& host = app->new_window({ site_a.url("/page"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app->set_active_window(host);
    until("site_a page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/page"sv;
    });
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "initial page background"sv);

    VERIFY(handle_epoch_command(host.view(), "/panel"sv));
    QPointer<QWidget> dock;
    until("chat side panel visible"sv, [&] {
        dock = host.current_tab()->findChild<QWidget*>("EpochChatDock");
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> panel = dock->findChild<WebContentView*>();
    VERIFY(panel);
    until("chat ready in panel"sv, [&] {
        return !panel->is_loading() && panel->url() == URL::URL::about("chat"sv) && panel->title() == "Chat"sv;
    });
    settle(200);

    // 1. /restyle shows Yes card before any model request; screenshot Yes card.
    ollama.push_sse(OllamaFixture::sse_text("body { background-color: #112233 !important; color: #ffffff !important; }\n.card { border-color: #335577 !important; }"sv));
    send_chat_question(*panel, QStringLiteral("/restyle make it navy with crisp white text"));
    wait_until_panel_contains(*panel, "Restyle 127.0.0.1?"sv, "restyle Yes card"sv);
    EXPECT_EQ(ollama.request_count(), 0u);
    clear_panel_selection(*panel);
    settle(80);
    save_test_window(host, "restyle-yes-card", panel);

    // 2. Approve Yes -> verify outline contains structure only and draft applies with Keep/Undo card.
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, "Restyled 127.0.0.1"sv, "restyle Keep/Undo card"sv);
    EXPECT_EQ(ollama.request_count(), 1u);
    auto sent_prompt = ollama.request_at(0);
    EXPECT(sent_prompt.contains("hero"sv));
    EXPECT(sent_prompt.contains("card"sv));
    EXPECT(!sent_prompt.contains("TOP_SECRET_PAGE_BODY_TEXT"sv));
    EXPECT(!sent_prompt.contains("SECRET_FORM_VALUE_XYZ"sv));
    EXPECT(!sent_prompt.contains("secret-link-target"sv));
    EXPECT(!sent_prompt.contains("/page"sv));

    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "draft CSS applied to page"sv);
    clear_panel_selection(*panel);
    settle(80);
    save_test_window(host, "restyle-keep-undo-card", panel);

    // 3. Undo reverts draft CSS cleanly.
    click_draft_button(*panel, 101., "Undone"sv, "click Restyle Undo button"sv);
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "reverted background after Undo"sv);

    // 4. Re-running /restyle in same chat skips Yes card, applies new draft, and Keep persists 0600 JSON.
    ollama.push_sse(OllamaFixture::sse_text("body { background-color: #112233 !important; color: #ffffff !important; }\n.card { background-color: #1a2d42 !important; border-color: #3a5a7c !important; }"sv));
    send_chat_question(*panel, QStringLiteral("/restyle navy ocean panel"));
    wait_until_panel_contains(*panel, "navy ocean panel"sv, "second restyle queued"sv);
    until("second restyle reply finished without second Yes card"sv, [&] {
        return ollama.request_count() == 2u && count_occurrences(read_panel_text(*panel), "Restyled 127.0.0.1"sv) == 2;
    });
    EXPECT(!read_panel_text(*panel).contains("Restyle 127.0.0.1?"sv));
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "second draft CSS applied"sv);

    click_draft_button(*panel, 54., "Kept"sv, "click Restyle Keep button"sv);
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "kept CSS active"sv);

    QString saved_styles_file;
    until("site-styles.json written"sv, [&] {
        QDirIterator it(scratch.path(), { QStringLiteral("site-styles.json") }, QDir::Files, QDirIterator::Subdirectories);
        if (!it.hasNext())
            return false;
        saved_styles_file = it.next();
        return !saved_styles_file.isEmpty();
    });
    struct stat st {};
    VERIFY(::stat(saved_styles_file.toUtf8().constData(), &st) == 0);
    EXPECT_EQ(st.st_mode & 0777, 0600);

    // Capture full restyled page screenshot (close dock cleanly after Keep).
    dock->hide();
    dock->deleteLater();
    settle(120);
    save_test_window(host, "restyle-page");

    // 5. Same-origin navigation keeps style; cross-origin navigation does not; password page refuses; dynamic password input removes style.
    host.current_tab()->navigate(site_a.url("/second"sv));
    until("second page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/second"sv;
    });
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "saved restyle applied on same-origin navigation"sv);

    host.current_tab()->navigate(site_b.url("/other"sv));
    until("cross-origin page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/other"sv;
    });
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle absent on cross-origin page"sv);

    host.current_tab()->navigate(site_a.url("/login-field"sv));
    until("login field page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/login-field"sv;
    });
    settle(100);
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle refused on password page"sv);

    host.current_tab()->navigate(site_a.url("/dynamic-field"sv));
    until("dynamic field page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/dynamic-field"sv;
    });
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "restyle applied before dynamic sensitive input"sv);
    click(host.view(), { 40., 40. });
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle removed when password input injected"sv);

    // Private fields inside a frame, and frames the page labels as payment frames, also refuse.
    auto open_path = [&](StringView path) {
        host.current_tab()->navigate(site_a.url(path));
        until(path, [&] {
            return !host.view().is_loading() && host.view().url().serialize_path() == path;
        });
    };
    open_path("/second"sv);
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "saved restyle still applies"sv);
    open_path("/frame-field"sv);
    settle(100);
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle refused with password field in frame"sv);
    open_path("/shop-frame"sv);
    settle(100);
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle refused with payment frame"sv);

    // 6. Private window never applies saved restyles and hides site menu controls.
    auto& priv = app->new_window({ site_a.url("/page"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    priv.resize(1280, 826);
    priv.setAttribute(Qt::WA_DontShowOnScreen);
    priv.show();
    until("private window loaded"sv, [&] {
        return !priv.view().is_loading() && priv.view().url().serialize_path() == "/page"sv;
    });
    wait_body_bg(priv.view(), "rgb(250, 250, 250)"sv, "restyle disabled in private window"sv);
    priv.current_tab()->show_site_settings_popover();
    VERIFY(priv.current_tab()->m_site_settings_popover);
    auto* priv_switch = priv.current_tab()->m_site_settings_popover->findChild<QCheckBox*>(QStringLiteral("restyleSwitch"));
    VERIFY(priv_switch && !priv_switch->isVisible());
    priv.current_tab()->m_site_settings_popover->close();
    priv.close();
    settle(80);

    // 7. Site menu On/Off, screenshot site menu, /restyle off, and Remove restyle.
    host.current_tab()->navigate(site_a.url("/page"sv));
    until("normal window back on /page"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/page"sv;
    });
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "restyle re-applied back on /page"sv);

    host.current_tab()->show_site_settings_popover();
    settle(140);
    auto popover = host.current_tab()->m_site_settings_popover;
    VERIFY(popover && popover->isVisible());
    auto* restyle_switch = popover->findChild<QCheckBox*>(QStringLiteral("restyleSwitch"));
    QPushButton* remove_btn = nullptr;
    for (auto* btn : popover->findChildren<QPushButton*>()) {
        if (btn->property("epochRemoveRestyle").toBool())
            remove_btn = btn;
    }
    VERIFY(restyle_switch && restyle_switch->isVisible() && restyle_switch->isChecked());
    VERIFY(remove_btn && remove_btn->isVisible());
    save_test_window(host, "restyle-site-menu");

    // Toggle Off -> removes style; Toggle On -> re-applies style.
    restyle_switch->click();
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "restyle turned off from site menu"sv);
    restyle_switch->click();
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "restyle turned back on from site menu"sv);
    popover->close();
    settle(60);

    // Test /restyle off in Chat panel.
    VERIFY(handle_epoch_command(host.view(), "/panel"sv));
    until("chat side panel reopened"sv, [&] {
        dock = host.current_tab()->findChild<QWidget*>("EpochChatDock");
        panel = dock ? dock->findChild<WebContentView*>() : nullptr;
        return dock && dock->isVisible() && panel && !panel->is_loading() && panel->title() == "Chat"sv;
    });
    settle(160);
    send_chat_question(*panel, QStringLiteral("/restyle off"));
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "/restyle off disabled saved style"sv);
    dock->hide();
    dock->deleteLater();
    settle(80);

    // Re-enable from site menu then click Remove restyle -> drops saved entry and hides controls.
    host.current_tab()->show_site_settings_popover();
    settle(80);
    restyle_switch->click();
    wait_body_bg(host.view(), "rgb(17, 34, 51)"sv, "re-enabled before removal"sv);
    remove_btn->click();
    wait_body_bg(host.view(), "rgb(250, 250, 250)"sv, "style removed by Remove restyle"sv);
    until("site menu controls hidden after Remove restyle"sv, [&] {
        return !restyle_switch->isVisible();
    });
    popover->close();
    alarm(0);
}

}
