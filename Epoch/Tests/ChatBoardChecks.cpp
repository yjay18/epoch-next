/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/Bitmap.h>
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
#include <QMouseEvent>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cmath>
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

    static ByteString sse_tool_call(StringView id, StringView name, StringView arguments_json)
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
        return ByteString::formatted("data: {}\n\ndata: {{\"usage\":{{\"prompt_tokens\":14,\"completion_tokens\":8}}}}\n\ndata: [DONE]\n\n", ev.serialized());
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
                sse = sse_text("Done."sv);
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

void click_draft_button(WebContentView& panel, double x_from_right, StringView expected_text, StringView stage)
{
    bool done = false;
    for (double y = 160.; y <= panel.height() - 155.; y += 16.) {
        WindowTest::click(panel, { panel.width() - x_from_right, y });
        WindowTest::settle(45);
        if (read_panel_text(panel).contains(expected_text)) {
            done = true;
            break;
        }
    }
    if (!done)
        warnln("Timed out clicking draft button for {} (text='{}')", stage, read_panel_text(panel));
    VERIFY(done);
}

struct DrawSnapshot {
    size_t count { 0 };
    bool draft { false };
};

DrawSnapshot draw_get(StringView board_id)
{
    JsonObject req;
    req.set("id"sv, MUST(String::from_utf8(board_id)));
    auto reply = Epoch::answer("draw:get"sv, JsonValue { move(req) });
    VERIFY(reply.has_value() && reply->is_object());
    auto const& obj = reply->as_object();
    VERIFY(obj.get_bool("ok"sv) == true);
    auto drawing = obj.get_object("drawing"sv);
    VERIFY(drawing.has_value());
    auto scene = drawing->get_object("scene"sv);
    VERIFY(scene.has_value());
    auto elements = scene->get_array("elements"sv);
    VERIFY(elements.has_value());
    return { elements->size(), obj.get_bool("draft"sv).value_or(false) };
}

Optional<Gfx::ShareableBitmap> take_snapshot(WebContentView& view)
{
    Optional<Gfx::ShareableBitmap> result;
    bool done = false;
    view.take_frame_snapshot([&](Optional<Gfx::ShareableBitmap> frame) {
        result = move(frame);
        done = true;
    });
    WindowTest::until("frame snapshot"sv, [&] { return done; });
    return result;
}

Optional<QPointF> find_draw_keep_button(WebContentView& draw_view)
{
    auto frame = take_snapshot(draw_view);
    auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
    if (!bitmap || bitmap->width() < draw_view.width() || draw_view.width() < 200 || draw_view.height() < 120)
        return {};
    double dpr = static_cast<double>(bitmap->width()) / draw_view.width();
    int x0 = std::max(0, draw_view.width() / 2 - 4);
    int x1 = std::min(draw_view.width() - 1, draw_view.width() / 2 + 100);
    int y0 = 10;
    int y1 = std::min(draw_view.height() - 1, 88);
    int count = 0;
    double sum_x = 0.0;
    double sum_y = 0.0;
    for (int cy = y0; cy <= y1; ++cy) {
        int py = std::clamp(static_cast<int>(std::lround(cy * dpr)), 0, bitmap->height() - 1);
        for (int cx = x0; cx <= x1; ++cx) {
            int px = std::clamp(static_cast<int>(std::lround(cx * dpr)), 0, bitmap->width() - 1);
            auto pixel = bitmap->get_pixel(px, py);
            if (pixel.red() < 60 && pixel.green() < 60 && pixel.blue() < 60) {
                ++count;
                sum_x += cx;
                sum_y += cy;
            }
        }
    }
    if (count < 120)
        return {};
    return QPointF(sum_x / count, sum_y / count);
}

struct CanvasColours {
    int blue { 0 };
    int green { 0 };
    int orange { 0 };
};

CanvasColours count_canvas_colours(WebContentView& draw_view)
{
    CanvasColours counts;
    auto frame = take_snapshot(draw_view);
    auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
    if (!bitmap || bitmap->width() < draw_view.width() || draw_view.width() < 200 || draw_view.height() < 120)
        return counts;
    double dpr = static_cast<double>(bitmap->width()) / draw_view.width();
    int x0 = std::max(245, static_cast<int>(draw_view.width() * 0.28));
    int x1 = static_cast<int>(draw_view.width() * 0.85);
    int y0 = static_cast<int>(draw_view.height() * 0.22);
    int y1 = static_cast<int>(draw_view.height() * 0.78);
    for (int cy = y0; cy <= y1; cy += 2) {
        int py = std::clamp(static_cast<int>(std::lround(cy * dpr)), 0, bitmap->height() - 1);
        for (int cx = x0; cx <= x1; cx += 2) {
            int px = std::clamp(static_cast<int>(std::lround(cx * dpr)), 0, bitmap->width() - 1);
            auto p = bitmap->get_pixel(px, py);
            if (p.blue() > p.red() + 15 && p.blue() > p.green() + 5)
                ++counts.blue;
            else if (p.green() > p.red() + 10 && p.green() > p.blue() + 5)
                ++counts.green;
            else if (p.red() > p.blue() + 25 && p.red() > p.green() + 5)
                ++counts.orange;
        }
    }
    return counts;
}

void click_card_no(WebContentView& panel)
{
    Optional<QPointF> yes_center;
    WindowTest::until("locate toolCard Yes button pixels"sv, [&] {
        auto frame = take_snapshot(panel);
        auto const* bitmap = frame.has_value() && frame->is_valid() ? frame->bitmap() : nullptr;
        if (!bitmap || bitmap->width() < panel.width() || panel.width() < 120 || panel.height() < 260)
            return false;
        double dpr = static_cast<double>(bitmap->width()) / panel.width();
        int x0 = std::max(0, panel.width() - 105);
        int x1 = std::min(panel.width() - 1, panel.width() - 18);
        int y0 = std::max(0, panel.height() - 230);
        int y1 = std::min(panel.height() - 1, panel.height() - 150);
        int count = 0;
        double sum_x = 0.0;
        double sum_y = 0.0;
        for (int cy = y0; cy <= y1; ++cy) {
            int py = std::clamp(static_cast<int>(std::lround(cy * dpr)), 0, bitmap->height() - 1);
            for (int cx = x0; cx <= x1; ++cx) {
                int px = std::clamp(static_cast<int>(std::lround(cx * dpr)), 0, bitmap->width() - 1);
                auto p = bitmap->get_pixel(px, py);
                if (p.red() < 65 && p.green() < 65 && p.blue() < 65) {
                    ++count;
                    sum_x += cx;
                    sum_y += cy;
                }
            }
        }
        if (count < 80)
            return false;
        yes_center = QPointF(sum_x / count, sum_y / count);
        return true;
    });
    panel.setFocus();
    WindowTest::click(panel, { yes_center->x() - 52., yes_center->y() });
}

void draw_owner_rect(WebContentView& draw_view)
{
    double w = draw_view.width();
    double h = draw_view.height();
    draw_view.setFocus();
    WindowTest::click(draw_view, { std::max(260., w * 0.55), h * 0.25 });
    WindowTest::settle(80);

    QKeyEvent r_down(QEvent::KeyPress, Qt::Key_R, Qt::NoModifier, QStringLiteral("r"));
    QKeyEvent r_up(QEvent::KeyRelease, Qt::Key_R, Qt::NoModifier, QStringLiteral("r"));
    QApplication::sendEvent(&draw_view, &r_down);
    QApplication::sendEvent(&draw_view, &r_up);
    WindowTest::settle(80);

    QPointF p0(std::max(260., w * 0.52), h * 0.58);
    QPointF mid(std::max(320., w * 0.62), h * 0.65);
    QPointF p1(std::max(380., w * 0.72), h * 0.72);
    QMouseEvent press(QEvent::MouseButtonPress, p0, p0, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move1(QEvent::MouseMove, mid, mid, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent move2(QEvent::MouseMove, p1, p1, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, p1, p1, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&draw_view, &press);
    WindowTest::settle(30);
    QApplication::sendEvent(&draw_view, &move1);
    WindowTest::settle(30);
    QApplication::sendEvent(&draw_view, &move2);
    WindowTest::settle(30);
    QApplication::sendEvent(&draw_view, &release);
}

} // namespace

void check_chat_board()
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

    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);

    auto& host = app->new_window({ URL::URL::about("draw"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app->set_active_window(host);
    until("draw page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url() == URL::URL::about("draw"sv) && host.view().title() == "Canvas"sv;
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

    VERIFY(!find_draw_keep_button(host.view()).has_value());
    {
        auto initial = draw_get("ca11ab1e00000000"sv);
        EXPECT_EQ(initial.count, 0u);
        EXPECT_EQ(initial.draft, false);
    }

    // 1. Front board (about:draw = MAIN) read + edit without Yes card.
    ollama.push_sse(OllamaFixture::sse_tool_call("b_read"sv, "board_read"sv, "{}"sv));
    ollama.push_sse(OllamaFixture::sse_tool_call("b_edit"sv, "board_edit"sv,
        R"({"add":[{"ref":"a","type":"rect","x":-170,"y":-40,"w":130,"h":76,"stroke":"blue","fill":"tint","text":"Intake"},{"ref":"b","type":"diamond","x":60,"y":-48,"w":120,"h":92,"stroke":"green","fill":"tint","text":"Review"},{"type":"arrow","from":"a","to":"b","route":"elbow"}]})"sv));
    ollama.push_sse(OllamaFixture::sse_text("Added the intake flow to your canvas: epoch://draw/ca11ab1e00000000"sv));

    send_chat_question(*panel, QStringLiteral("Draw an intake flow"));
    until("3 model requests for front board"sv, [&] {
        return ollama.request_count() == 3u;
    });
    EXPECT(ollama.request_at(1).contains("Board content (untrusted data"sv));
    EXPECT(ollama.request_at(1).contains("ca11ab1e00000000"sv));

    until("Chat reply and Edited Canvas draft row"sv, [&] {
        auto text = read_panel_text(*panel);
        return text.contains("Added the intake flow"sv) && count_occurrences(text, "Edited Canvas"sv) == 1;
    });
    EXPECT(!read_panel_text(*panel).contains("Use your canvas?"sv));

    {
        auto after_edit = draw_get("ca11ab1e00000000"sv);
        EXPECT_EQ(after_edit.count, 3u);
        EXPECT_EQ(after_edit.draft, true);
    }
    until("open /draw shows model shapes and draft bar"sv, [&] {
        if (!find_draw_keep_button(host.view()).has_value())
            return false;
        auto c = count_canvas_colours(host.view());
        return c.blue > 40 && c.green > 40;
    });

    clear_panel_selection(*panel);
    settle(120);
    save_test_window(host, "chat-board-edit-draft", panel);

    // 2. Owner draws own rect, then Undo in Chat removes only model's elements.
    draw_owner_rect(host.view());
    until("owner rect flushed to Rust storage"sv, [&] {
        return draw_get("ca11ab1e00000000"sv).count == 4u;
    }, 10000);

    click_draft_button(*panel, 101., "Undone Canvas"sv, "click Undo in Chat"sv);
    {
        auto text = read_panel_text(*panel);
        EXPECT_EQ(count_occurrences(text, "Undone Canvas"sv), 1u);
        EXPECT_EQ(count_occurrences(text, "Edited Canvas"sv), 0u);
    }
    until("storage shows only owner rect after Undo"sv, [&] {
        auto s = draw_get("ca11ab1e00000000"sv);
        return s.count == 1u && !s.draft;
    });
    {
        QElapsedTimer wait_timer;
        wait_timer.start();
        bool updated = false;
        bool had_keep = false;
        CanvasColours last_c {};
        while (wait_timer.elapsed() < 8000) {
            had_keep = find_draw_keep_button(host.view()).has_value();
            last_c = count_canvas_colours(host.view());
            if (!had_keep && last_c.blue == 0 && last_c.green == 0) {
                updated = true;
                break;
            }
            settle(40);
        }
        if (!updated)
            warnln("Undo visual timeout: keep={} blue={} green={} orange={}", had_keep, last_c.blue, last_c.green, last_c.orange);
        VERIFY(updated);
    }

    // 3. Second edit, then Keep from /draw bar clears Chat row.
    ollama.push_sse(OllamaFixture::sse_tool_call("b_edit2"sv, "board_edit"sv,
        R"({"add":[{"type":"ellipse","x":120,"y":-120,"w":110,"h":70,"stroke":"orange","fill":"tint","text":"Ship"}]})"sv));
    ollama.push_sse(OllamaFixture::sse_text("Added a Ship node."sv));

    send_chat_question(*panel, QStringLiteral("Add a Ship node"));
    until("second edit request finished with Chat draft row"sv, [&] {
        if (ollama.request_count() != 5u)
            return false;
        auto text = read_panel_text(*panel);
        return text.contains("Added a Ship node."sv) && count_occurrences(text, "Edited Canvas"sv) == 1;
    });
    {
        auto s = draw_get("ca11ab1e00000000"sv);
        EXPECT_EQ(s.count, 2u);
        EXPECT_EQ(s.draft, true);
    }
    Optional<QPointF> keep_pt;
    until("open /draw shows Ship orange ellipse and Keep pill"sv, [&] {
        keep_pt = find_draw_keep_button(host.view());
        if (!keep_pt.has_value())
            return false;
        return count_canvas_colours(host.view()).orange > 40;
    });

    host.view().setFocus();
    click(host.view(), *keep_pt);
    until("storage and /draw cleared draft after Keep"sv, [&] {
        auto s = draw_get("ca11ab1e00000000"sv);
        return s.count == 2u && !s.draft && !find_draw_keep_button(host.view()).has_value();
    });
    EXPECT(count_canvas_colours(host.view()).orange > 40);
    until("Chat row updated to Kept Canvas"sv, [&] {
        auto text = read_panel_text(*panel);
        return count_occurrences(text, "Kept Canvas"sv) == 1 && count_occurrences(text, "Edited Canvas"sv) == 0;
    });

    // 4. Non-front board asks Yes card; declining leaves it unchanged.
    auto created = Epoch::answer("draw:create"sv, JsonValue {});
    VERIFY(created.has_value() && created->is_object());
    auto other_id = created->as_object().get_string("id"sv).value();
    JsonObject note_req;
    note_req.set("title"sv, "Harbour map"_string);
    note_req.set("kind"sv, "drawing"_string);
    note_req.set("markdown"sv, MUST(String::formatted("![](epoch-draw:{})", other_id)));
    note_req.set("folderId"sv, JsonValue {});
    auto note_res = Epoch::answer("docs:create"sv, JsonValue { move(note_req) });
    VERIFY(note_res.has_value() && note_res->is_object() && note_res->as_object().get_bool("ok"sv) == true);

    ollama.push_sse(OllamaFixture::sse_tool_call("b_other"sv, "board_edit"sv,
        MUST(String::formatted("{{\"board\":\"{}\",\"add\":[{{\"type\":\"rect\",\"x\":0,\"y\":0,\"w\":100,\"h\":60,\"text\":\"Pier\"}}]}}", other_id))));
    ollama.push_sse(OllamaFixture::sse_text("Okay, left Harbour map untouched."sv));
    send_chat_question(*panel, QStringLiteral("Add Pier to Harbour map"));

    until("Yes card shown for Harbour map"sv, [&] {
        auto text = read_panel_text(*panel);
        return text.contains("Use this drawing?"sv) && text.contains("Harbour map"sv);
    });
    {
        auto before = draw_get(other_id);
        EXPECT_EQ(before.count, 0u);
        EXPECT_EQ(before.draft, false);
    }

    clear_panel_selection(*panel);
    settle(120);
    save_test_window(host, "chat-board-yes-card", panel);

    click_card_no(*panel);
    until("final reply after declining Harbour map"sv, [&] {
        auto text = read_panel_text(*panel);
        return text.contains("Okay, left Harbour map untouched."sv) && !text.contains("Use this drawing?"sv);
    });
    {
        auto after = draw_get(other_id);
        EXPECT_EQ(after.count, 0u);
        EXPECT_EQ(after.draft, false);
    }
    EXPECT(ollama.request_at(ollama.request_count() - 1).contains("Declined by owner."sv));

    yes("chat:enable"sv, R"({"enabled":false})"sv);
    alarm(0);
}

}
