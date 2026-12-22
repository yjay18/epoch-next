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
#include <Epoch/ChatAgent.h>
#include <Epoch/Epoch.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QDir>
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
#include <thread>
#include <unistd.h>

namespace Ladybird {
namespace {

class OllamaFixture {
public:
    using Handler = Function<ByteString(ByteString const&)>;

    OllamaFixture()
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
        push_handler([sse = move(sse)](ByteString const&) { return sse; });
    }

    void push_handler(Handler handler)
    {
        std::lock_guard lock(m_mutex);
        m_queue.push_back(move(handler));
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
    static ByteString tool_sse(StringView id, StringView name, StringView arguments_json)
    {
        JsonObject fn;
        fn.set("name"sv, name);
        fn.set("arguments"sv, arguments_json);
        JsonObject tc;
        tc.set("index"sv, 0);
        tc.set("id"sv, id);
        tc.set("type"sv, "function"sv);
        tc.set("function"sv, move(fn));
        JsonArray tcs;
        tcs.must_append(move(tc));
        JsonObject delta;
        delta.set("tool_calls"sv, move(tcs));
        JsonObject choice;
        choice.set("delta"sv, move(delta));
        choice.set("finish_reason"sv, "tool_calls"sv);
        JsonArray choices;
        choices.must_append(move(choice));
        JsonObject ev;
        ev.set("choices"sv, move(choices));
        return ByteString::formatted("data: {}\n\ndata: {{\"usage\":{{\"prompt_tokens\":10,\"completion_tokens\":5}}}}\n\ndata: [DONE]\n\n", ev.serialized());
    }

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
            int ready = ::poll(&pfd, 1, 40);
            if (ready <= 0)
                continue;
            int client = ::accept(m_listen_fd, nullptr, nullptr);
            if (client < 0)
                continue;
            ByteBuffer raw;
            char buf[8192];
            Optional<size_t> expected_total;
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (!m_stop.load() && std::chrono::steady_clock::now() < deadline) {
                pollfd cpfd { client, POLLIN, 0 };
                int r = ::poll(&cpfd, 1, 25);
                if (r <= 0)
                    continue;
                ssize_t n = ::recv(client, buf, sizeof(buf), 0);
                if (n <= 0)
                    break;
                raw.append(ReadonlyBytes { reinterpret_cast<u8 const*>(buf), static_cast<size_t>(n) });
                auto view = StringView { raw.bytes() };
                if (auto header_end = view.find("\r\n\r\n"sv); header_end.has_value()) {
                    size_t body_offset = *header_end + 4;
                    size_t content_len = parse_content_length(view.substring_view(0, *header_end)).value_or(0);
                    expected_total = body_offset + content_len;
                    if (raw.size() >= *expected_total)
                        break;
                }
            }
            ByteString body;
            auto view = StringView { raw.bytes() };
            if (auto header_end = view.find("\r\n\r\n"sv); header_end.has_value())
                body = ByteString(view.substring_view(*header_end + 4));
            Handler handler;
            {
                std::lock_guard lock(m_mutex);
                m_requests.append(body);
                if (!m_queue.empty()) {
                    handler = move(m_queue.front());
                    m_queue.pop_front();
                }
            }
            ByteString sse = handler
                ? handler(body)
                : ByteString("data: {\"choices\":[{\"delta\":{\"content\":\"Done.\"}}]}\n\ndata: [DONE]\n\n");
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

public:
    static ByteString sse_tool_call(StringView id, StringView name, StringView arguments_json)
    {
        return tool_sse(id, name, arguments_json);
    }

    static ByteString sse_text(StringView text)
    {
        JsonObject delta;
        delta.set("content"sv, text);
        JsonObject choice;
        choice.set("delta"sv, move(delta));
        JsonArray choices;
        choices.must_append(move(choice));
        JsonObject ev;
        ev.set("choices"sv, move(choices));
        return ByteString::formatted("data: {}\n\ndata: {{\"usage\":{{\"prompt_tokens\":14,\"completion_tokens\":8}}}}\n\ndata: [DONE]\n\n", ev.serialized());
    }

private:
    int m_listen_fd { -1 };
    u16 m_port { 0 };
    std::atomic<bool> m_stop { false };
    std::mutex m_mutex;
    std::deque<Handler> m_queue;
    Vector<ByteString> m_requests;
    std::thread m_thread;
};

struct HttpRecord {
    ByteString method;
    ByteString path;
    ByteString headers;
    ByteString body;
};

class CookieSite {
public:
    explicit CookieSite(Function<ByteString(HttpRecord const&)> handler)
        : m_handler(move(handler))
        , m_server(MUST(Core::TCPServer::try_create()))
    {
        MUST(m_server->listen({ 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto socket = MUST(m_server->accept());
            auto* client = socket.ptr();
            client->on_ready_to_read = [this, client, raw = ByteBuffer {}]() mutable {
                u8 buffer[8192];
                auto part = client->read_some(buffer);
                if (part.is_error() || part.value().is_empty() || raw.size() > 65536) {
                    client->close();
                    return;
                }
                raw.append(part.value());
                auto text = StringView { raw.bytes() };
                auto header_end = text.find("\r\n\r\n"sv);
                if (!header_end.has_value())
                    return;
                size_t content_len = 0;
                for (auto line : text.substring_view(0, *header_end).split_view('\n')) {
                    auto t = line.trim_whitespace();
                    if (t.length() > 15 && t.substring_view(0, 15).equals_ignoring_ascii_case("content-length:"sv))
                        content_len = t.substring_view(15).trim_whitespace().to_number<size_t>().value_or(0);
                }
                if (raw.size() < *header_end + 4 + content_len)
                    return;
                auto first_line_end = text.find("\r\n"sv).value_or(*header_end);
                auto parts = text.substring_view(0, first_line_end).split_view(' ');
                HttpRecord rec;
                rec.method = parts.size() > 0 ? ByteString(parts[0]) : ByteString {};
                rec.path = parts.size() > 1 ? ByteString(parts[1]) : ByteString { "/"sv };
                rec.headers = ByteString(text.substring_view(0, *header_end));
                rec.body = ByteString(text.substring_view(*header_end + 4));
                records.append(rec);
                auto resp = m_handler(rec);
                (void)client->write_until_depleted(resp.bytes());
                client->close();
            };
            m_sockets.append(move(socket));
        };
    }

    URL::URL url(StringView path) const
    {
        return URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}{}", m_server->local_port().value(), path))).value();
    }

    Vector<HttpRecord> records;

private:
    Function<ByteString(HttpRecord const&)> m_handler;
    NonnullRefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_sockets;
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

void wait_until_panel_contains(WebContentView& panel, OllamaFixture& ollama, StringView needle, StringView stage)
{
    QTimer wake;
    wake.start(40);
    QTimer limit;
    limit.setSingleShot(true);
    limit.start(8000);
    bool matched = false;
    Core::EventLoop::current().spin_until([&] {
        if (read_panel_text(panel).contains(needle)) {
            matched = true;
            return true;
        }
        return !limit.isActive();
    });
    if (!matched) {
        dbgln("ChatAgentChecks timeout at '{}': panel size={}x{}, requests={}, text='{}'",
            stage, panel.width(), panel.height(), ollama.request_count(), read_panel_text(panel));
    }
    VERIFY(matched);
}

Optional<i64> find_control_ref_in_request(ByteString const& body, StringView label)
{
    auto parsed = JsonValue::from_string(body);
    if (parsed.is_error() || !parsed.value().is_object())
        return {};
    auto const* msgs = parsed.value().as_object().get_array("messages"sv).ptr();
    if (!msgs || msgs->is_empty())
        return {};
    auto last_content = msgs->at(msgs->size() - 1).as_object().get_string("content"sv);
    if (!last_content.has_value())
        return {};
    auto content = last_content->bytes_as_string_view();
    auto nl = content.find('\n');
    auto payload = nl.has_value() ? content.substring_view(*nl + 1) : content;
    auto inner = JsonValue::from_string(payload);
    if (inner.is_error() || !inner.value().is_object())
        return {};
    auto const* controls = inner.value().as_object().get_array("controls"sv).ptr();
    if (!controls)
        return {};
    for (auto const& item : controls->values()) {
        if (!item.is_object())
            continue;
        if (item.as_object().get_string("label"sv) == label)
            return item.as_object().get_integer<i64>("ref"sv);
    }
    return {};
}

} // namespace

void check_chat_agent()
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

    Vector<ByteString> submitted_orders;
    LocalPages site_b([&](StringView path) {
        if (path == "/away"sv)
            return ByteString("<!doctype html><link rel=icon href=data:,><title>External site</title><p>Cross-site destination</p>");
        return ByteString("<!doctype html><link rel=icon href=data:,><title>Other</title>");
    });
    auto away_href = site_b.url("/away"sv).serialize();

    CookieSite site_a([&](HttpRecord const& req) -> ByteString {
        if (req.path == "/billing/invoices"sv) {
            ByteString body = "<!doctype html><link rel=icon href=data:,><title>Monthly billing</title><main><h1>Account billing statement</h1><p>Invoice #4821 — Total due: £42.00 for October harbour berth.</p></main>";
            return ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.length(), body);
        }
        if (req.path == "/ghost-page"sv) {
            ByteString body = "<!doctype html><link rel=icon href=data:,><title>Ghost notice</title><main><p>High water at 06:40 on the north pier.</p><form method=\"POST\" action=\"/ghost-post\"><button type=\"submit\">Send note</button></form></main>";
            return ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.length(), body);
        }
        if (req.path == "/order"sv && req.method == "POST"sv) {
            if (req.headers.contains("Cookie: session=owner_cookie"sv))
                submitted_orders.append(req.body);
            ByteString body = "<!doctype html><link rel=icon href=data:,><title>Order placed</title><p>Order confirmation #901.</p>";
            return ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.length(), body);
        }
        if (req.path == "/app"sv) {
            ByteString body = ByteString::formatted(R"html(<!doctype html><link rel=icon href=data:,><title>Harbour Desk</title>
                <main><h1>Harbour supplies</h1><p>Welcome back to your desk.</p>
                <form method="POST" action="/order">
                  <label>Item <input name="item" aria-label="Item"></label>
                  <label>Password <input type="password" name="pin" aria-label="Password"></label>
                  <button type="button" onclick="document.getElementById('pingState').textContent='Pinged'">Ping</button>
                  <span id="pingState">Idle</span>
                  <button type="submit">Send order</button>
                </form>
                <a href="{}">Leave site</a></main>)html",
                away_href);
            return ByteString::formatted("HTTP/1.1 200 OK\r\nSet-Cookie: session=owner_cookie; Path=/\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.length(), body);
        }
        ByteString body = "<!doctype html><link rel=icon href=data:,><title>Blank</title>";
        return ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.length(), body);
    });

    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);

    auto& host = app->new_window({ site_a.url("/billing/invoices"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app->set_active_window(host);
    until("billing page loaded"sv, [&] {
        return host.view().title() == "Monthly billing"sv && !host.view().is_loading();
    });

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

    // 1. Billing read_page test (owner addition).
    ollama.push_sse(OllamaFixture::sse_tool_call("tc_1"sv, "read_page"sv, "{}"sv));
    ollama.push_sse(OllamaFixture::sse_text("Your invoice #4821 total is £42.00."sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("tc_2"sv, "read_page"sv, "{}"sv));

    send_chat_question(*panel, QStringLiteral("What is due on this page?"));
    wait_until_panel_contains(*panel, ollama, "It's an account or billing page."sv, "read_page billing consent card"sv);
    auto card_text = read_panel_text(*panel);
    EXPECT(card_text.contains("Monthly billing"sv));
    EXPECT(card_text.contains("127.0.0.1"sv));
    EXPECT_EQ(ollama.request_count(), 1u);
    EXPECT(!ollama.request_at(0).contains("Monthly billing"sv));
    EXPECT(!ollama.request_at(0).contains("/billing/invoices"sv));
    clear_panel_selection(*panel);
    save_test_window(host, "chat-read-billing-card", panel);

    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "£42.00"sv, "billing reply finished"sv);
    EXPECT_EQ(ollama.request_count(), 2u);
    EXPECT(ollama.request_at(1).contains("Invoice #4821"sv));

    send_chat_question(*panel, QStringLiteral("Check the invoice again"));
    wait_until_panel_contains(*panel, ollama, "It's an account or billing page."sv, "billing asks again next turn"sv);
    click(*panel, { panel->width() - 36., panel->height() - 62. });
    settle(120);
    click(*panel, { 55., 25. });
    settle(120);

    // 2. Navigate regular tab to /app (sets owner_cookie) and start Ghost-tab /do read + submit refusal test.
    host.current_tab()->navigate(site_a.url("/app"sv));
    until("harbour desk loaded"sv, [&] {
        return host.view().title() == "Harbour Desk"sv && !host.view().is_loading();
    });
    settle(120);

    auto ghost_url = site_a.url("/ghost-page"sv).serialize();
    ollama.push_sse(OllamaFixture::sse_tool_call("g_1"sv, "open"sv, MUST(String::formatted("{{\"url\":\"{}\"}}", ghost_url))));
    ollama.push_sse(OllamaFixture::sse_tool_call("g_2"sv, "read"sv, R"({"tab":"ghost-1"})"sv));
    ollama.push_handler([](ByteString const& body) {
        auto submit_ref = find_control_ref_in_request(body, "Send note"sv);
        VERIFY(submit_ref.has_value());
        return OllamaFixture::sse_tool_call("g_3"sv, "submit"sv, MUST(String::formatted("{{\"tab\":\"ghost-1\",\"ref\":{}}}", *submit_ref)));
    });
    ollama.push_sse(OllamaFixture::sse_text("North pier high water is 06:40."sv));

    send_chat_question(*panel, QStringLiteral("/do read north pier time"));
    wait_until_panel_contains(*panel, ollama, "06:40"sv, "ghost /do reply complete"sv);

    // Verify Ghost tab used a separate session (never sent owner_cookie) and submit refusal occurred.
    bool saw_ghost = false;
    for (auto const& rec : site_a.records) {
        if (rec.path == "/ghost-page"sv) {
            saw_ghost = true;
            EXPECT(!rec.headers.contains("owner_cookie"sv));
        }
        EXPECT(rec.path != "/ghost-post"sv);
    }
    VERIFY(saw_ghost);
    EXPECT(ollama.request_at(ollama.request_count() - 1).contains("Ghost tabs never submit forms"sv));

    // Re-open side panel / clear by starting new chat? Just keep chatting cleanly — or send another /do!
    // Actually pressing New chat clears history cleanly so panel geometry for #toolCard stays crisp.
    // Re-open /panel so the signed-in /do conversation starts cleanly on the active /app tab.
    host.current_tab()->findChild<QWidget*>("EpochChatDock")->deleteLater();
    settle(80);
    VERIFY(handle_epoch_command(host.view(), "/panel"sv));
    until("fresh chat panel for signed-in test"sv, [&] {
        dock = host.current_tab()->findChild<QWidget*>("EpochChatDock");
        if (!dock)
            return false;
        panel = dock->findChild<WebContentView*>();
        return panel && !panel->is_loading() && panel->title() == "Chat"sv;
    });
    settle(200);

    // 3. Signed-in regular tab /do test: Yes card -> indicator banner -> read once -> batch -> submit Yes card -> password pause -> cross-site lapse.
    ollama.push_sse(OllamaFixture::sse_tool_call("s_open"sv, "open"sv, R"({"current":true,"mode":"tab"})"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("s_read"sv, "read"sv, R"({"tab":"tab-1"})"sv));
    i64 send_order_ref = -1;
    i64 ping_ref = -1;
    i64 password_ref = -1;
    ollama.push_handler([&](ByteString const& body) {
        auto item_ref = find_control_ref_in_request(body, "Item"sv);
        auto p_ref = find_control_ref_in_request(body, "Ping"sv);
        auto pw_ref = find_control_ref_in_request(body, "Password"sv);
        auto sub_ref = find_control_ref_in_request(body, "Send order"sv);
        if (!item_ref.has_value() || !p_ref.has_value() || !pw_ref.has_value() || !sub_ref.has_value())
            warnln("The page read is missing a control. Request: {}", body);
        VERIFY(item_ref.has_value() && p_ref.has_value() && pw_ref.has_value() && sub_ref.has_value());
        EXPECT(!body.contains("owner_cookie"sv));
        ping_ref = *p_ref;
        password_ref = *pw_ref;
        send_order_ref = *sub_ref;
        return OllamaFixture::sse_tool_call("s_type"sv, "type"sv, MUST(String::formatted("{{\"tab\":\"tab-1\",\"ref\":{},\"text\":\"Rope coil\"}}", *item_ref)));
    });
    ollama.push_handler([&](ByteString const&) {
        return OllamaFixture::sse_tool_call("s_click"sv, "click"sv, MUST(String::formatted("{{\"tab\":\"tab-1\",\"ref\":{}}}", ping_ref)));
    });
    ollama.push_handler([&](ByteString const&) {
        return OllamaFixture::sse_tool_call("s_submit"sv, "click"sv, MUST(String::formatted("{{\"tab\":\"tab-1\",\"ref\":{}}}", send_order_ref)));
    });
    ollama.push_sse(OllamaFixture::sse_text("Submitted Rope coil order."sv));

    send_chat_question(*panel, QStringLiteral("/do place an order for Rope coil"));
    wait_until_panel_contains(*panel, ollama, "Let Chat use"sv, "per-tab Yes card"sv);
    clear_panel_selection(*panel);
    save_test_window(host, "agent-tab-access", panel);

    // Click Yes to grant per-tab access -> indicator banner must appear with Take control + Stop.
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    QPointer<QWidget> banner;
    until("floating agent indicator banner visible"sv, [&] {
        banner = host.findChild<QWidget*>(QStringLiteral("epochAgentBanner"));
        return banner && banner->isVisible();
    });
    VERIFY(banner->findChild<QPushButton*>(QStringLiteral("epochAgentTakeControl")));
    VERIFY(banner->findChild<QPushButton*>(QStringLiteral("epochAgentStop")));
    wait_until_panel_contains(*panel, ollama, "Read text on 127.0.0.1?"sv, "once-per-site text consent card"sv);
    clear_panel_selection(*panel);
    save_test_window(host, "agent-indicator", panel);

    // Click Yes for page text -> LLM runs type(Item) which asks batch Yes card.
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Allow up to 4 actions on 127.0.0.1?"sv, "batch consent card"sv);

    // Click Yes for batch -> type + Ping click run in same batch -> Submit click triggers standalone submit Yes card!
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Submit “Send order” on 127.0.0.1?"sv, "standalone submit Yes card"sv);
    EXPECT_EQ(submitted_orders.size(), 0u);
    clear_panel_selection(*panel);
    save_test_window(host, "agent-submit-card", panel);

    // Click Yes on submit card -> form actually POSTs with owner_cookie + typed value!
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Submitted Rope coil order."sv, "order submitted"sv);
    EXPECT_EQ(submitted_orders.size(), 1u);
    EXPECT(submitted_orders[0].contains("Rope"sv) && submitted_orders[0].contains("coil"sv));
    until("banner removed after task end"sv, [&] {
        return !host.findChild<QWidget*>(QStringLiteral("epochAgentBanner"));
    });

    // 4. Sensitive field refusal + Focus pause + Cross-site lapse on signed-in tab.
    host.current_tab()->navigate(site_a.url("/app"sv));
    until("harbour desk reloaded"sv, [&] {
        return host.view().title() == "Harbour Desk"sv && !host.view().is_loading();
    });
    ollama.push_sse(OllamaFixture::sse_tool_call("f_open"sv, "open"sv, R"({"current":true,"mode":"tab"})"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("f_read"sv, "read"sv, R"({"tab":"tab-1"})"sv));
    ollama.push_handler([&](ByteString const& body) {
        auto pw_ref = find_control_ref_in_request(body, "Password"sv);
        VERIFY(pw_ref.has_value());
        return OllamaFixture::sse_tool_call("f_pw"sv, "type"sv, MUST(String::formatted("{{\"tab\":\"tab-1\",\"ref\":{},\"text\":\"hunter2\"}}", *pw_ref)));
    });
    ollama.push_sse(OllamaFixture::sse_tool_call("f_reopen"sv, "open"sv, R"({"current":true,"mode":"tab"})"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("f_read2"sv, "read"sv, R"({"tab":"tab-1"})"sv));
    ollama.push_handler([&](ByteString const& body) {
        auto p_ref = find_control_ref_in_request(body, "Ping"sv);
        VERIFY(p_ref.has_value());
        return OllamaFixture::sse_tool_call("f_ping"sv, "click"sv, MUST(String::formatted("{{\"tab\":\"tab-1\",\"ref\":{}}}", *p_ref)));
    });
    ollama.push_sse(OllamaFixture::sse_text("Access lapsed cleanly."sv));

    send_chat_question(*panel, QStringLiteral("/do enter pin and continue"));
    wait_until_panel_contains(*panel, ollama, "Let Chat use"sv, "second task tab Yes card"sv);
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Read text on 127.0.0.1?"sv, "second task read Yes card"sv);
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    // Now model attempts type on Password -> must NOT type "hunter2", releases banner & shows takeover card!
    wait_until_panel_contains(*panel, ollama, "Take control on 127.0.0.1 to enter private details"sv, "sensitive takeover card"sv);
    EXPECT(!host.findChild<QWidget*>(QStringLiteral("epochAgentBanner")));
    EXPECT(!submitted_orders[0].contains("hunter2"sv));

    // Click Continue -> LLM calls open(current:true), asks Yes card -> approve -> banner back -> read2 -> click(Ping) pauses on batch card!
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Let Chat use"sv, "re-grant Yes card after takeover"sv);
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    until("banner restored after re-grant"sv, [&] {
        return host.findChild<QWidget*>(QStringLiteral("epochAgentBanner")) != nullptr;
    });
    wait_until_panel_contains(*panel, ollama, "Allow up to 4 actions on 127.0.0.1?"sv, "pause on batch card before cross-site nav"sv);
    // Cross-site navigation must lapse access immediately and clear banner.
    host.current_tab()->navigate(site_b.url("/away"sv));
    until("cross-site navigation complete"sv, [&] {
        return host.view().title() == "External site"sv && !host.view().is_loading();
    });
    until("banner removed after cross-site navigation"sv, [&] {
        return !host.findChild<QWidget*>(QStringLiteral("epochAgentBanner"));
    });
    // Answering the stale batch Yes card must refuse cross-site and let model finish cleanly.
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Access lapsed cleanly."sv, "cross-site refusal finished"sv);

    // 5. Focus pause removes the banner and shows a pause card.
    host.current_tab()->navigate(site_a.url("/app"sv));
    until("back at harbour desk"sv, [&] {
        return host.view().title() == "Harbour Desk"sv && !host.view().is_loading();
    });
    ollama.push_sse(OllamaFixture::sse_tool_call("foc_open"sv, "open"sv, R"({"current":true,"mode":"tab"})"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("foc_read"sv, "read"sv, R"({"tab":"tab-1"})"sv));
    send_chat_question(*panel, QStringLiteral("/do pause during focus"));
    wait_until_panel_contains(*panel, ollama, "Let Chat use"sv, "focus task tab Yes card"sv);
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    until("banner visible before Focus pause"sv, [&] {
        return host.findChild<QWidget*>(QStringLiteral("epochAgentBanner")) != nullptr;
    });
    wait_until_panel_contains(*panel, ollama, "Read text on 127.0.0.1?"sv, "focus task paused on read card"sv);
    ChatAgent::pause_all("Focus"sv);
    until("banner cleared on Focus pause"sv, [&] {
        return !host.findChild<QWidget*>(QStringLiteral("epochAgentBanner"));
    });
    wait_until_panel_contains(*panel, ollama, "Task paused for Focus"sv, "Focus pause card visible"sv);
    click(*panel, { panel->width() - 36., panel->height() - 62. });
    settle(120);
    click(*panel, { 55., 25. });
    settle(120);

    // 6. Chat Notes tools: create, update owner note with confirmation card, Keep/Undo bar.
    JsonObject seed_req;
    seed_req.set("title"sv, "Harbour checklist"_string);
    seed_req.set("markdown"sv, "Original line"_string);
    seed_req.set("folderId"sv, JsonValue {});
    auto seed_res = Epoch::answer("docs:create"sv, JsonValue { move(seed_req) });
    VERIFY(seed_res.has_value() && seed_res->is_object());
    auto seed_doc = seed_res->as_object().get_object("doc"sv);
    VERIFY(seed_doc.has_value());
    auto owner_note_id = seed_doc->get_string("id"sv).value();

    ollama.push_sse(OllamaFixture::sse_tool_call("n_create"sv, "doc_create"sv,
        R"({"title":"Tide report","markdown":"High water at 07:15."})"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("n_update"sv, "doc_update"sv,
        MUST(String::formatted("{{\"id\":\"{}\",\"append\":\"\\n- Check mooring lines\"}}", owner_note_id))));
    ollama.push_sse(OllamaFixture::sse_text("Created Tide report and updated Harbour checklist."sv));

    send_chat_question(*panel, QStringLiteral("Create a Tide report note and update Harbour checklist"));
    wait_until_panel_contains(*panel, ollama, "Edit “Harbour checklist”?"sv, "notes update Yes card"sv);
    clear_panel_selection(*panel);
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "Updated “Harbour checklist”"sv, "notes Keep/Undo rows"sv);
    auto notes_panel_text = read_panel_text(*panel);
    EXPECT(notes_panel_text.contains("Created Tide report and updated Harbour checklist."sv));
    EXPECT(notes_panel_text.contains("Created “Tide report”"sv));
    EXPECT(notes_panel_text.contains("Updated “Harbour checklist”"sv));
    clear_panel_selection(*panel);
    save_test_window(host, "chat-notes-tools", panel);

    JsonObject get_req;
    get_req.set("id"sv, owner_note_id);
    auto get_res = Epoch::answer("docs:get"sv, JsonValue { get_req });
    VERIFY(get_res.has_value() && get_res->is_object());
    auto updated_doc = get_res->as_object().get_object("doc"sv);
    VERIFY(updated_doc.has_value());
    EXPECT_EQ(updated_doc->get_string("markdown"sv).value(), "Original line\n- Check mooring lines"_string);
    EXPECT_EQ(updated_doc->get_string("by"sv).value(), "ai"_string);

    // Click Undo on row 2 ("Updated “Harbour checklist”") and verify restoration, then Keep on row 1.
    click(*panel, { panel->width() - 101., 326. });
    wait_until_panel_contains(*panel, ollama, "Undone “Harbour checklist”"sv, "notes Undo clicked"sv);
    auto after_undo = Epoch::answer("docs:get"sv, JsonValue { get_req });
    VERIFY(after_undo.has_value() && after_undo->is_object());
    auto undone_doc = after_undo->as_object().get_object("doc"sv);
    VERIFY(undone_doc.has_value());
    EXPECT_EQ(undone_doc->get_string("markdown"sv).value(), "Original line"_string);
    EXPECT_EQ(undone_doc->get_string("by"sv).value(), "owner"_string);
    click(*panel, { panel->width() - 54., 272.5 });
    wait_until_panel_contains(*panel, ollama, "Kept “Tide report”"sv, "notes Keep clicked"sv);

    yes("chat:enable"sv, R"({"enabled":false})"sv);
    alarm(0);
}

}
