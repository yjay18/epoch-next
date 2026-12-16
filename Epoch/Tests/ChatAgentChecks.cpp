/*
 * Copyright (c) 2026-present, the Epoch Next developers.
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
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QPointer>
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
        std::lock_guard lock(m_mutex);
        m_queue.push_back(move(sse));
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
            ByteString sse;
            {
                std::lock_guard lock(m_mutex);
                m_requests.append(body);
                if (!m_queue.empty()) {
                    sse = move(m_queue.front());
                    m_queue.pop_front();
                } else {
                    sse = ByteString("data: {\"choices\":[{\"delta\":{\"content\":\"Done.\"}}]}\n\ndata: [DONE]\n\n");
                }
            }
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
    std::deque<ByteString> m_queue;
    Vector<ByteString> m_requests;
    std::thread m_thread;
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

void send_chat_question(WebContentView& panel, QString const& text)
{
    panel.setFocus();
    WindowTest::click(panel, { panel.width() * .52, panel.height() - 116. });
    WindowTest::settle(80);
    QInputMethodEvent commit(QString {}, {});
    commit.setCommitString(text);
    QApplication::sendEvent(&panel, &commit);
    WindowTest::settle(60);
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

} // namespace

void check_chat_agent()
{
    using namespace WindowTest;
    alarm(85);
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

    LocalPages site([&](StringView path) {
        if (path == "/billing/invoices"sv) {
            return ByteString(R"html(<!doctype html><link rel=icon href=data:,><title>Monthly billing</title>
                <main><h1>Account billing statement</h1>
                <p>Invoice #4821 — Total due: £42.00 for October harbour berth.</p></main>)html");
        }
        return ByteString("<!doctype html><link rel=icon href=data:,><title>Blank</title>");
    });

    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);

    auto& host = app->new_window({ site.url("/billing/invoices"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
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
    settle(220);

    // 1. Side-panel read_page on /billing/invoices: must ask Yes/No card with reason, never send URL/title/text before Yes.
    ollama.push_sse(OllamaFixture::sse_tool_call("tc_1"sv, "read_page"sv, "{}"sv));
    ollama.push_sse(OllamaFixture::sse_text("Your invoice #4821 total is £42.00."sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("tc_2"sv, "read_page"sv, "{}"sv));

    send_chat_question(*panel, QStringLiteral("What is due on this page?"));
    wait_until_panel_contains(*panel, ollama, "It's an account or billing page."sv, "read_page billing consent card"sv);
    auto card_text = read_panel_text(*panel);
    EXPECT(card_text.contains("Monthly billing"sv));
    EXPECT(card_text.contains("127.0.0.1"sv));

    // Before clicking Yes: only 1 provider request was sent, and it contains neither title nor billing URL nor invoice text.
    EXPECT_EQ(ollama.request_count(), 1u);
    auto req1 = ollama.request_at(0);
    EXPECT(!req1.contains("Monthly billing"sv));
    EXPECT(!req1.contains("/billing/invoices"sv));
    EXPECT(!req1.contains("4821"sv));

    settle(80);
    save_test_window(host, "chat-read-billing-card", panel);

    // Click Yes inside #toolCard (bottom-right of #toolCard right above #composer in narrow panel).
    click(*panel, { panel->width() - 48., panel->height() - 178. });
    wait_until_panel_contains(*panel, ollama, "£42.00"sv, "billing reply finished"sv);

    EXPECT_EQ(ollama.request_count(), 2u);
    auto req2 = ollama.request_at(1);
    EXPECT(req2.contains("Invoice #4821"sv));
    EXPECT(req2.contains("untrusted"sv));

    // 2. Second turn on the same billing page MUST ask again (account/billing pages never remember Yes).
    send_chat_question(*panel, QStringLiteral("Check the invoice again"));
    wait_until_panel_contains(*panel, ollama, "It's an account or billing page."sv, "billing page asks again on next turn"sv);
    EXPECT_EQ(ollama.request_count(), 3u);

    // Stop via #stop button in bottom-right of #composer.
    click(*panel, { panel->width() - 36., panel->height() - 62. });
    settle(120);
    yes("chat:enable"sv, R"({"enabled":false})"sv);
    alarm(0);
}

}
