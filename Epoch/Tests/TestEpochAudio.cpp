/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/MediaClock.h>
#include <Epoch/PlayerTransport.h>
#include <Epoch/SpectrumSource.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/Page/InputEvent.h>

using namespace Epoch::TestPage;

TEST_CASE(lyrics_clock_only_tracks_the_requested_view_and_follows_rate_pause_and_seek)
{
    WebView::MediaSessionCoordinator coordinator;
    WebView::MediaSessionSource source { 11, Web::PageId { 111 } };
    auto now = MonotonicTime::now();
    auto then = now - AK::Duration::from_milliseconds(1200);
    WebView::NowPlayingState state;
    coordinator.update(source, state, {});
    EXPECT_EQ(coordinator.source_for_view(11).value().page_id, Web::PageId { 111 });
    EXPECT(!coordinator.source_for_view(12).has_value());
    EXPECT(!Epoch::playback_position_ms(coordinator, 11, now).has_value());
    state.position = Web::MediaSession::MediaSessionPositionState { 240., 1.5, 6., then };
    state.playback_state = Web::Bindings::MediaSessionPlaybackState::Playing;
    coordinator.update(source, state, {});
    EXPECT_EQ(Epoch::playback_position_ms(coordinator, 11, now).value(), 7800u);
    EXPECT(!Epoch::playback_position_ms(coordinator, 12, now).has_value());
    state.playback_state = Web::Bindings::MediaSessionPlaybackState::Paused;
    state.position->position = 2.25;
    coordinator.update(source, state, {});
    EXPECT_EQ(Epoch::playback_position_ms(coordinator, 11, now).value(), 2250u);
    state.position->position = 240.5;
    coordinator.update(source, state, {});
    EXPECT(!Epoch::playback_position_ms(coordinator, 11, now).has_value());
    state.position->position = 239.9;
    state.playback_state = Web::Bindings::MediaSessionPlaybackState::Playing;
    coordinator.update(source, state, {});
    EXPECT_EQ(Epoch::playback_position_ms(coordinator, 11, now).value(), 240000u);
    coordinator.remove_view(11);
    EXPECT(!coordinator.source_for_view(11).has_value());
    EXPECT(!Epoch::playback_position_ms(coordinator, 11, now).has_value());
}

TEST_CASE(rendered_audio_reaches_the_level_meter_only_during_authorized_playback)
{
    Test::HeadlessTestEnvironment environment { "TestEpochAudio"sv, 35 };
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
    EXPECT(!Epoch::playback_source(view.ptr()));
    auto press_play = [&] {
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
    };
    press_play();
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
    auto page = Epoch::playback_source(view.ptr());
    VERIFY(page);
    auto levels = [&] {
        Optional<ByteString> result;
        page->client().request_epoch_spectrum(page->id(), 51, false, [&](ByteString data) {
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
    VERIFY(high.length() == 72);
    auto full = high.bytes()[71];
    auto verify_gain = [&](int expected, size_t count) {
        size_t consecutive = 0;
        for (size_t i = 0; i < count + 25; ++i) {
            (void)wait_for([] { return false; }, 66);
            auto packet = levels();
            if (packet.length() != 72 || abs(packet.bytes()[71] - expected) > 3) {
                consecutive = 0;
                continue;
            }
            if (++consecutive == count) {
                outln("Native tab volume {}%, measured level {}, expected {}", view->epoch_volume(), packet.bytes()[71], expected);
                return true;
            }
        }
        return false;
    };
    // 20 log10(0.3) dB, quantized over the 70 dB display range.
    view->set_epoch_volume(30);
    EXPECT(verify_gain(full - 38, 16));
    view->set_epoch_volume(0);
    EXPECT(verify_gain(0, 3));
    EXPECT(view->is_playing_audio());
    EXPECT(view->page_mute_state() == Web::HTML::MuteState::Unmuted);
    view->set_epoch_volume(100);
    EXPECT(verify_gain(full, 3));
    view->toggle_page_mute_state();
    EXPECT(!Epoch::playback_source(view.ptr()));
    EXPECT(levels().is_empty());
    page->client().request_epoch_spectrum(page->id(), 51, true, nullptr);
    run(*view, "tone.stop(); await ctx.close();"sv);
    EXPECT(wait_for([&] { return !view->is_playing_audio(); }));
    EXPECT(!view->is_capturing_audio());

    // Unlike the oscillator, a normal <audio> has a finite timeline. Generate
    // a local WAV so the test needs neither a codec download nor a sound device.
    view->toggle_page_mute_state();
    run(*view, R"JS(
        const samples = 8000 * 24;
        const wav = new ArrayBuffer(44 + samples * 2);
        const data = new DataView(wav);
        const word = (offset, text) => { for (let i=0; i<text.length; i++) data.setUint8(offset+i, text.charCodeAt(i)); };
        word(0,"RIFF"); data.setUint32(4,wav.byteLength-8,true); word(8,"WAVEfmt ");
        data.setUint32(16,16,true); data.setUint16(20,1,true); data.setUint16(22,1,true);
        data.setUint32(24,8000,true); data.setUint32(28,16000,true);
        data.setUint16(32,2,true); data.setUint16(34,16,true);
        word(36,"data"); data.setUint32(40,samples*2,true);
        for (let i=0;i<samples;i++) data.setInt16(44+2*i,Math.round(6500*Math.sin(i*Math.PI/10)),true);
        window.player = new Audio(URL.createObjectURL(new Blob([wav],{type:"audio/wav"})));
        document.body.append(player);
        navigator.mediaSession.metadata = new MediaMetadata({title:"Field recording",artist:"Alta"});
        document.querySelector("button").onclick = () => player.play();
    )JS"sv);
    press_play();
    run(*view, R"JS(
        await until(() => player.currentTime > .1 && !player.paused, "native media playback");
    )JS"sv);
    auto position = [&] {
        return Epoch::playback_position_ms(app->media_session_coordinator(), view->view_id(), MonotonicTime::now());
    };
    VERIFY(wait_for([&] { return position().has_value() && Epoch::playback_source(view.ptr()); }));
    auto initial = *position();
    EXPECT(initial < 10000u);
    run(*view, R"JS(
        player.currentTime = 14;
        await until(() => player.currentTime >= 13.8 && !player.seeking, "native seek");
    )JS"sv);
    VERIFY(wait_for([&] { return position().value_or(0) >= 13600u; }, 2500));
    outln("HTML audio clock before seek: {} ms, after seek: {} ms", initial, *position());
    Epoch::PlayerTransport controls(app->media_session_coordinator());
    auto card = [&]() {
        auto value = controls.describe(view.ptr());
        return value.has_value() ? value->as_object() : JsonObject {};
    };
    VERIFY(wait_for([&] { return card().get_string("title"sv) == "Field recording"sv; }));
    auto current = card();
    EXPECT(current.get_string("artist"sv) == "Alta"sv);
    EXPECT(!current.has("address"sv));
    EXPECT_EQ(current.get_object("time"sv)->get_u64("duration"sv).value(), 24000u);
    auto command = [&](JsonObject const& state, StringView action, u64 time = 0) {
        JsonObject request;
        request.set("view"sv, view->view_id());
        request.set("action"sv, MUST(String::from_utf8(action)));
        request.set("key"sv, state.get_string("key"sv).value());
        request.set("position"sv, time);
        return controls.perform(view.ptr(), request);
    };
    EXPECT(!command(current, "seek"sv, 42000u));
    VERIFY(command(current, "pause"sv));
    VERIFY(wait_for([&] { return card().get_string("toggle"sv) == "play"sv; }));
    run(*view, "expect(player.paused, 'pause via Media Session');"sv);
    EXPECT(!command(current, "pause"sv));
    auto paused = card();
    VERIFY(command(paused, "seek"sv, 3200u));
    run(*view, R"JS(
        await until(() => !player.seeking && Math.abs(player.currentTime - 3.2) < .1, "seek from mini-player");
        expect(player.paused, "seeking resumed the paused track");
    )JS"sv);
    VERIFY(command(card(), "play"sv));
    VERIFY(wait_for([&] { return card().get_string("toggle"sv) == "pause"sv && view->is_playing_audio(); }));
    run(*view, "expect(!player.paused, 'resume via Media Session');"sv);
    current = card();
    run(*view, "navigator.mediaSession.metadata = new MediaMetadata({title:'Second take',artist:'Alta'});"sv);
    VERIFY(wait_for([&] { return card().get_string("title"sv) == "Second take"sv; }));
    EXPECT(!command(current, "pause"sv));
    outln("Native player paused, sought to 3.2 s, resumed, and rejected stale state and track changes");
    view->set_epoch_volume(0);
    EXPECT(verify_gain(0, 3));
    run(*view, "expect(player.volume === 1 && !player.muted && !player.paused, 'page media state is independent');"sv);
    page->client().request_epoch_spectrum(page->id(), 51, true, nullptr);
    run(*view, "player.pause(); URL.revokeObjectURL(player.src);"sv);
    EXPECT(wait_for([&] { return !view->is_playing_audio(); }));
    load(*view, url);
    EXPECT_EQ(view->epoch_volume(), 0);
    press_play();
    VERIFY(wait_for([&] { return view->is_playing_audio(); }));
    page = Epoch::playback_source(view.ptr());
    VERIFY(page);
    EXPECT(verify_gain(0, 3));
    view->set_epoch_volume(100);
    EXPECT(verify_gain(full, 3));
    page->client().request_epoch_spectrum(page->id(), 51, true, nullptr);
    run(*view, "tone.stop(); await ctx.close();"sv);
    EXPECT(wait_for([&] { return !view->is_playing_audio(); }));
}
