/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "PageTest.h"
#include <Dot/SpectrumSource.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/Page/InputEvent.h>

using namespace Dot::TestPage;

TEST_CASE(rendered_audio_reaches_the_level_meter_only_during_authorized_playback)
{
    Test::HeadlessTestEnvironment environment { "TestDotAudio"sv, 35 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    // The real AudioServer is launched with --headless and discards all output.
    VERIFY(WebView::Application::browser_options().headless_mode == WebView::HeadlessMode::Test);
    auto server = TRY_OR_FAIL(Core::TCPServer::try_create());
    TRY_OR_FAIL(server->listen({ 127, 0, 0, 1 }, 0));
    Vector<NonnullOwnPtr<Core::TCPSocket>> sockets;
    server->on_ready_to_accept = [&] {
        auto socket = MUST(server->accept());
        auto* client = socket.ptr();
        client->on_ready_to_read = [client, request = ByteBuffer {}]() mutable {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            request.append(part);
            if (!StringView { request.bytes() }.contains("\r\n\r\n"sv))
                return;
            constexpr auto html = R"HTML(<!doctype html><link rel=icon href="data:,">
                <button style="position:fixed;inset:0">Test playback</button>
                <script>
                document.querySelector("button").onclick = async () => {
                    window.ctx = new AudioContext();
                    window.tone = ctx.createOscillator();
                    const gain = ctx.createGain();
                    gain.gain.value = 0.3;
                    tone.frequency.value = 330;
                    tone.connect(gain).connect(ctx.destination);
                    tone.start();
                    await ctx.resume();
                };
                </script>)HTML"sv;
            auto response = ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", html.length(), html);
            MUST(client->write_until_depleted(response.bytes()));
            client->close();
        };
        sockets.append(move(socket));
    };
    auto view = make_view();
    auto url = MUST(String::formatted("http://127.0.0.1:{}/oscillator", server->local_port().value()));
    load(*view, url);
    EXPECT(!Dot::playback_source(view.ptr()));
    for (auto type : { Web::MouseEvent::Type::MouseDown, Web::MouseEvent::Type::MouseUp }) {
        view->enqueue_input_event(Web::MouseEvent {
            .type = type,
            .position = { 100, 100 },
            .screen_position = { 100, 100 },
            .button = Web::UIEvents::MouseButton::Primary,
            .buttons = type == Web::MouseEvent::Type::MouseDown ? Web::UIEvents::MouseButton::Primary : Web::UIEvents::MouseButton::None,
            .click_count = 1,
        });
    }
    run(*view, R"JS(
        await until(() => window.ctx?.state === "running", "WebAudio did not start");
    )JS"sv);
    auto& loop = Core::EventLoop::current();
    auto wait_for = [&](auto condition, int milliseconds = 6000) {
        bool timeout = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(milliseconds), [&] { timeout = true; });
        timer->start();
        loop.spin_until([&] { return timeout || condition(); });
        return !timeout;
    };
    VERIFY(wait_for([&] { return view->is_playing_audio(); }));
    EXPECT(!view->is_capturing_audio());
    auto page = Dot::playback_source(view.ptr());
    VERIFY(page);
    auto levels = [&] {
        Optional<ByteString> result;
        page->client().request_dot_spectrum(page->id(), 51, false, [&](ByteString data) {
            result = move(data);
        });
        VERIFY(wait_for([&] { return result.has_value(); }));
        return result.release_value();
    };
    EXPECT(levels().is_empty());
    auto measure = [&](size_t band, size_t other) {
        // The rolling window straddles the change in frequency. Wait for
        // two settled packets, including the absence of the old tone.
        size_t consecutive = 0;
        for (size_t tries = 0; tries < 25; ++tries) {
            (void)wait_for([] { return false; }, 66);
            auto packet = levels();
            if (packet.length() != 72 || packet.bytes()[band] < 180 || packet.bytes()[other] >= 75) {
                consecutive = 0;
                continue;
            }
            if (++consecutive < 2)
                continue;
            outln("WebAudio 72-byte packet, 150–450 Hz {}, 4.5–10 kHz {}, total {}", packet.bytes()[66], packet.bytes()[69], packet.bytes()[71]);
            return packet;
        }
        FAIL("Did not receive the selected tone");
        return ByteString {};
    };
    auto bass = measure(66, 69);
    EXPECT(bass.length() == 72 && bass.bytes()[69] < 75);
    run(*view, "tone.frequency.value = 6100;"sv);
    auto high = measure(69, 66);
    EXPECT(high.length() == 72 && high.bytes()[66] < 75);
    view->toggle_page_mute_state();
    EXPECT(!Dot::playback_source(view.ptr()));
    EXPECT(levels().is_empty());
    page->client().request_dot_spectrum(page->id(), 51, true, nullptr);
    run(*view, "tone.stop(); await ctx.close();"sv);
    EXPECT(wait_for([&] { return !view->is_playing_audio(); }));
    EXPECT(!view->is_capturing_audio());
}
