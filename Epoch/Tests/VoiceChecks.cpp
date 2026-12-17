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
#include <AK/ScopeGuard.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Dictation.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/Voice.h>
#include <LibCore/EventLoop.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QPointer>
#include <QShortcut>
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
            Optional<size_t> expected_total;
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
                    sse = "data: {\"choices\":[{\"delta\":{\"content\":\"Done.\"}}]}\n\ndata: [DONE]\n\n";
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

    int m_listen_fd { -1 };
    u16 m_port { 0 };
    std::atomic<bool> m_stop { false };
    std::mutex m_mutex;
    std::deque<ByteString> m_queue;
    Vector<ByteString> m_requests;
    std::thread m_thread;
};

struct FakeVoiceEnv {
    Epoch::VoiceAvailability availability { Epoch::VoiceAvailability::Available };
    bool speech_enabled { true };
    int rec_starts { 0 };
    int rec_stops { 0 };
    bool listening { false };
    Epoch::RecognitionCallbacks callbacks;

    int speak_calls { 0 };
    int voice_stops { 0 };
    Vector<String> spoken;
    Function<void(bool)> speak_done;

    void partial(StringView text)
    {
        if (listening && callbacks.on_partial)
            callbacks.on_partial(MUST(String::from_utf8(text)));
    }

    void final_result(StringView text)
    {
        if (listening && callbacks.on_final) {
            listening = false;
            callbacks.on_final(MUST(String::from_utf8(text)));
        }
    }

    void deny_permission()
    {
        availability = Epoch::VoiceAvailability::Unavailable;
        Epoch::notify_voice_availability_changed();
        if (listening && callbacks.on_error) {
            listening = false;
            callbacks.on_error(true);
        }
    }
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

QMenu* find_epoch_tools_menu(BrowserWindow& window)
{
    for (auto* menu : window.findChildren<QMenu*>()) {
        if (menu->title() == QStringLiteral("Epoch Next tools"))
            return menu;
    }
    return nullptr;
}

bool menu_has_dictate(QMenu& menu)
{
    emit menu.aboutToShow();
    for (auto* action : menu.actions()) {
        if (action->objectName() == QStringLiteral("epochDictateMenuAction"))
            return true;
    }
    return false;
}

}

void check_voice()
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

    FakeVoiceEnv fake;
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestEpochWindow";
    char flag[] = "--profile-path";
    char* argv[] = { name, flag, profile_path.data(), nullptr };
    StringView strings[] = { "TestEpochWindow"sv, "--profile-path"sv, { profile_path.data(), static_cast<size_t>(profile_path.size()) } };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    auto app = MUST(Application::create({ .argc = 3, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(!app->profile_is_temporary());

    Epoch::set_recogniser_factory_for_testing([&]() -> OwnPtr<Epoch::SpeechRecogniser> {
        class FakeRecogniser final : public Epoch::SpeechRecogniser {
        public:
            explicit FakeRecogniser(FakeVoiceEnv& env)
                : m_env(env)
            {
            }
            virtual Epoch::VoiceAvailability availability() const override { return m_env.availability; }
            virtual void start(Epoch::RecognitionCallbacks cb) override
            {
                ++m_env.rec_starts;
                m_env.listening = true;
                m_env.callbacks = move(cb);
                if (m_env.callbacks.on_ready)
                    m_env.callbacks.on_ready();
            }
            virtual void stop() override
            {
                if (m_env.listening) {
                    m_env.listening = false;
                    m_env.callbacks = {};
                }
                ++m_env.rec_stops;
            }
            virtual bool is_listening() const override { return m_env.listening; }

        private:
            FakeVoiceEnv& m_env;
        };
        return make<FakeRecogniser>(fake);
    });
    Epoch::set_voice_factory_for_testing([&]() -> OwnPtr<Epoch::Voice> {
        if (!fake.speech_enabled)
            return {};
        class FakeVoice final : public Epoch::Voice {
        public:
            explicit FakeVoice(FakeVoiceEnv& env)
                : m_env(env)
            {
            }
            virtual bool speak(String const& text, u32, Function<void(bool)> done) override
            {
                ++m_env.speak_calls;
                m_env.spoken.append(text);
                m_env.speak_done = move(done);
                return true;
            }
            virtual void stop() override
            {
                ++m_env.voice_stops;
                m_env.speak_done = nullptr;
            }

        private:
            FakeVoiceEnv& m_env;
        };
        return make<FakeVoice>(fake);
    });
    ScopeGuard clear_factories([] {
        Epoch::set_recogniser_factory_for_testing({});
        Epoch::set_voice_factory_for_testing({});
    });

    LocalPages site([](StringView path) -> ByteString {
        if (path == "/form"sv) {
            return R"html(<!doctype html><link rel=icon href=data:,><title>Protected fields</title>
<style>body{background:#fafafa;color:#222;margin:0;font-family:system-ui}input{display:block;font-size:15px;padding:8px}</style>
<input id="pw" type="password" style="position:fixed;left:40px;top:40px;width:320px;height:44px">
<input id="otp" type="text" autocomplete="one-time-code" style="position:fixed;left:40px;top:110px;width:320px;height:44px">
<input id="cc" type="text" autocomplete="cc-number" style="position:fixed;left:40px;top:180px;width:320px;height:44px">
<script>
const sync=()=>{document.title='sec:'+pw.value+'|'+otp.value+'|'+cc.value;};
for (const el of [pw,otp,cc]) el.addEventListener('input', sync);
</script>)html";
        }
        return R"html(<!doctype html><link rel=icon href=data:,><title>Harbour notes</title>
<style>body{background:#fffefa;color:#272623;margin:0;font-family:system-ui}input,textarea{font-size:15px;padding:10px;border:1px solid #d5d3cc;border-radius:8px}</style>
<input id="note" type="text" placeholder="Dictate here" style="position:fixed;left:40px;top:40px;width:360px;height:44px">
<textarea id="memo" placeholder="Notes" style="position:fixed;left:40px;top:110px;width:360px;height:90px"></textarea>
<script>
const sync=()=>{document.title='val:'+note.value+'|memo:'+memo.value;};
note.addEventListener('input', sync);
memo.addEventListener('input', sync);
</script>)html";
    });

    auto yes = [](StringView method, StringView data) {
        auto result = Epoch::answer(method, MUST(JsonValue::from_string(data)));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
    };
    yes("chat:enable"sv, R"({"enabled":true})"sv);
    yes("chat:configure"sv, R"({"provider":"ollama","model":"small:latest","length":1024,"dailyRequests":30})"sv);

    auto& host = app->new_window({ site.url("/compose"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 826);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app->set_active_window(host);
    until("compose page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/compose"sv;
    });
    settle(120);

    // 1. Dictate menu item and shortcut exist in regular window.
    auto* dictate_shortcut = host.findChild<QShortcut*>(QStringLiteral("epochDictateShortcut"));
    VERIFY(dictate_shortcut && dictate_shortcut->key() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    auto* tools_menu = find_epoch_tools_menu(host);
    VERIFY(tools_menu && menu_has_dictate(*tools_menu));

    // 2. Focus #note, dictate via /dictate, screenshot listening indicator, stop on second press.
    click(host.view(), { 120., 62. });
    settle(80);
    VERIFY(handle_epoch_command(host.view(), "/dictate"sv));
    until("dictation started on /compose"sv, [&] {
        auto* ind = host.view().findChild<QWidget*>(QStringLiteral("epochDictationIndicator"));
        return fake.listening && ind && ind->isVisible();
    });
    EXPECT_EQ(fake.rec_starts, 1);
    fake.partial("Notes on the harbour"sv);
    settle(60);
    save_test_window(host, "voice-dictation-listening");

    VERIFY(handle_epoch_command(host.view(), "/dictate"sv));
    until("dictation committed and mic released"sv, [&] {
        return !fake.listening && fake.rec_stops == 1 && host.view().title() == "val:Notes on the harbour|memo:"sv;
    });
    until("dictation indicator removed"sv, [&] {
        return !host.view().findChild<QWidget*>(QStringLiteral("epochDictationIndicator"));
    });
    settle(20);

    // 3. Escape cancels without typing and releases microphone.
    emit dictate_shortcut->activated();
    until("dictation started via shortcut"sv, [&] {
        return fake.listening && fake.rec_starts == 2;
    });
    fake.partial("ignored words"sv);
    settle(40);
    QKeyEvent esc_down(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QKeyEvent esc_up(QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&host.view(), &esc_down);
    QApplication::sendEvent(&host.view(), &esc_up);
    until("escape cancelled dictation"sv, [&] {
        return !fake.listening && fake.rec_stops == 2 && !epoch_dictation_active();
    });
    settle(80);
    EXPECT_EQ(host.view().title(), "val:Notes on the harbour|memo:"sv);

    // 4. Silence (~2 seconds) stops listening, releases microphone, and inserts transcript into textarea.
    click(host.view(), { 120., 145. });
    settle(80);
    toggle_epoch_dictation(host.view());
    until("dictation started on textarea"sv, [&] {
        return fake.listening && fake.rec_starts == 3;
    });
    fake.partial("Second line here"sv);
    until("silence timer committed transcript"sv, [&] {
        return !fake.listening && fake.rec_stops == 3 && host.view().title() == "val:Notes on the harbour|memo:Second line here"sv;
    }, 4500);

    // 5. Refuse password, one-time-code and payment fields before opening the microphone.
    host.current_tab()->navigate(site.url("/form"sv));
    until("protected fields page loaded"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/form"sv;
    });
    settle(120);
    for (double y : { 62., 132., 202. }) {
        click(host.view(), { 120., y });
        settle(80);
        toggle_epoch_dictation(host.view());
        settle(180);
        EXPECT_EQ(fake.rec_starts, 3);
        VERIFY(!epoch_dictation_active());
    }
    EXPECT_EQ(host.view().title(), "Protected fields"sv);

    // 6. Refuse private windows and presentation mode without opening the microphone.
    auto& priv = app->new_window({ site.url("/compose"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    priv.resize(1000, 720);
    priv.setAttribute(Qt::WA_DontShowOnScreen);
    priv.show();
    until("private window loaded"sv, [&] {
        return !priv.view().is_loading() && priv.view().url().serialize_path() == "/compose"sv;
    });
    VERIFY(!priv.findChild<QShortcut*>(QStringLiteral("epochDictateShortcut")));
    click(priv.view(), { 120., 62. });
    settle(80);
    toggle_epoch_dictation(priv.view());
    settle(150);
    EXPECT_EQ(fake.rec_starts, 3);
    priv.close();
    settle(80);

    host.current_tab()->navigate(site.url("/compose"sv));
    until("back on /compose"sv, [&] {
        return !host.view().is_loading() && host.view().url().serialize_path() == "/compose"sv;
    });
    settle(100);
    click(host.view(), { 120., 62. });
    settle(60);
    toggle_epoch_presentation(host);
    until("presentation active"sv, [&] { return epoch_presenting(host.view()); });
    toggle_epoch_dictation(host.view());
    settle(150);
    EXPECT_EQ(fake.rec_starts, 3);
    toggle_epoch_presentation(host);
    until("presentation ended"sv, [&] { return !epoch_presenting(host.view()); });
    settle(80);

    // 7. Voice chat in Chat side panel: mic button, Speak replies switch, auto-send, Stop speaking, permission denial.
    VERIFY(handle_epoch_command(host.view(), "/panel"sv));
    QPointer<QWidget> dock;
    until("chat side panel visible"sv, [&] {
        dock = host.current_tab()->findChild<QWidget*>(QStringLiteral("EpochChatDock"));
        return dock && dock->isVisible();
    });
    QPointer<WebContentView> panel = dock->findChild<WebContentView*>();
    VERIFY(panel);
    until("chat ready in panel"sv, [&] {
        return !panel->is_loading() && panel->url() == URL::URL::about("chat"sv) && panel->title() == "Chat"sv;
    });
    settle(180);

    auto mic_pos = [&]() -> QPointF {
        return { panel->width() - 77.5, panel->height() - 57.5 };
    };
    auto stop_pos = [&]() -> QPointF {
        return { panel->width() - 78.5, panel->height() - 57.5 };
    };
    auto q_pos = [&]() -> QPointF {
        return { panel->width() * .52, panel->height() - 116. };
    };

    save_test_window(host, "voice-composer-mic", panel);

    // Open Chat settings and turn on Speak replies.
    ollama.push_sse(R"({"data":[{"id":"small:latest"}]})");
    click(*panel, { panel->width() - 25., 25. });
    until("settings opened and models loaded"sv, [&] {
        return ollama.request_count() == 1u;
    });
    settle(140);
    // In narrow side-panel layout with Ollama (local) selected, Speak replies row sits near H/2 + 150 and Save near H/2 + 205.
    click(*panel, { panel->width() - 55., panel->height() * .5 + 150. });
    settle(100);
    save_test_window(host, "voice-speak-replies", panel);
    click(*panel, { panel->width() - 82., panel->height() * .5 + 205. });
    settle(160);

    // Click mic in composer -> listening indicator visible, live partial in composer -> screenshot -> final sends question.
    click(*panel, mic_pos());
    until("voice chat listening"sv, [&] {
        return fake.listening && fake.rec_starts == 4;
    });
    fake.partial("What is the harbour forecast today?"sv);
    until("partial shown in chat composer"sv, [&] {
        return read_panel_text(*panel).contains("Listening"sv);
    });
    clear_panel_selection(*panel);
    settle(60);
    save_test_window(host, "voice-chat-listening", panel);

    ollama.push_sse(OllamaFixture::sse_text("**Clear** skies and calm seas."sv));
    fake.final_result("What is the harbour forecast today?"sv);
    until("voice question sent and spoken"sv, [&] {
        return !fake.listening && ollama.request_count() == 2u && fake.speak_calls == 1 && read_panel_text(*panel).contains("calm seas"sv);
    });
    EXPECT(ollama.request_at(1).contains("What is the harbour forecast today?"sv));
    EXPECT_EQ(fake.spoken.last(), "Clear skies and calm seas."sv);

    // Stop button stops speaking.
    click(*panel, stop_pos());
    until("speech stopped via Stop button"sv, [&] { return fake.voice_stops >= 1; });

    // Sending a new question stops speaking too.
    ollama.push_sse(OllamaFixture::sse_text("High water at 17:40."sv));
    click(*panel, q_pos());
    settle(60);
    for (QChar ch : QStringLiteral("High water?")) {
        QKeyEvent down(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
        QKeyEvent up(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch));
        QApplication::sendEvent(panel, &down);
        QApplication::sendEvent(panel, &up);
    }
    QKeyEvent ret_down(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, "\r");
    QKeyEvent ret_up(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier, "\r");
    QApplication::sendEvent(panel, &ret_down);
    QApplication::sendEvent(panel, &ret_up);
    until("second reply spoken"sv, [&] { return ollama.request_count() == 3u && fake.speak_calls == 2; });

    int stops_before_new_q = fake.voice_stops;
    ollama.push_sse(OllamaFixture::sse_text("You're welcome."sv));
    click(*panel, q_pos());
    settle(60);
    for (QChar ch : QStringLiteral("Thanks")) {
        QKeyEvent down(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
        QKeyEvent up(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch));
        QApplication::sendEvent(panel, &down);
        QApplication::sendEvent(panel, &up);
    }
    QApplication::sendEvent(panel, &ret_down);
    QApplication::sendEvent(panel, &ret_up);
    until("new question stopped active speech"sv, [&] {
        return fake.voice_stops > stops_before_new_q && ollama.request_count() == 4u;
    });
    until("third reply completed and spoken"sv, [&] {
        return fake.speak_calls == 3 && read_panel_text(*panel).contains("welcome"sv);
    });
    if (fake.speak_done)
        fake.speak_done(true);

    // Permission denial hides voice controls in Chat and menu with no explanation.
    click(*panel, mic_pos());
    until("listening before permission denial"sv, [&] { return fake.listening; });
    fake.deny_permission();
    until("controls hidden after permission denial"sv, [&] {
        return !fake.listening;
    });
    settle(120);
    // Clicking where the mic button was no longer starts recognition, and no error explanation appears.
    click(*panel, mic_pos());
    settle(120);
    EXPECT_EQ(fake.rec_starts, 5);
    EXPECT(!read_panel_text(*panel).contains("unavailable"sv));
    VERIFY(!menu_has_dictate(*tools_menu));

    alarm(0);
}

}
