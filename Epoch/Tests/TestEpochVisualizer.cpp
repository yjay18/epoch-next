/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/VisualizerBridge.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/HTML/VisibilityState.h>

using namespace Epoch::TestPage;

namespace {

class Fixture final : public Epoch::VisualizerBridge {
public:
    AK_ALLOC_WITH_KMALLOC;
    Fixture(u64 page, bool is_private)
        : VisualizerBridge(page, is_private)
        , m_page(page)
    {
    }

    bool active { false };
    bool hold { false };
    bool gone { false };
    size_t frames { 0 };
    size_t lists { 0 };
    size_t releases { 0 };
    u64 held { 0 };
    bool asks_for_clock { false };
    Optional<u64> position { 1250u };

    void deliver(u64 frame)
    {
        u8 levels[72];
        for (size_t i = 0; i < 72; ++i)
            levels[i] = 90 + (i * 3 + frame * 11) % 161;
        levels_ready(frame, ByteString { ReadonlyBytes { levels, 72 } }, asks_for_clock ? position : Optional<u64> {});
    }

private:
    virtual bool take_activation() override { return active; }
    virtual void send(String const& name, JsonValue const& payload) override
    {
        auto text = payload.serialized();
        EXPECT(!text.contains("hidden-secret"sv));
        EXPECT(!text.contains("\"view\":"sv));
        EXPECT(!text.contains("\"native\":"sv));
        EXPECT(!text.contains("\"levels\":"sv));
        EXPECT(!text.contains("\"position\":"sv));
        if (auto* ui = WebView::ApplicationWebUI::find(m_page))
            ui->send_to_page(name, payload);
    }
    virtual Optional<JsonObject> window_tabs() override
    {
        ++lists;
        return MUST(JsonValue::from_string(R"JSON({"tabs":[
            {"view":101,"title":"Night Drive · FM","url":"https://radio.example/listen?q=hidden-secret"},
            {"view":102,"title":"<img src=x onerror=alert(1)>","url":"https://music.example/hidden-secret"},
            {"view":103,"title":"Private","url":"https://closed.test/?token=hidden-secret"}
        ]})JSON"sv))
            .as_object();
    }
    virtual bool connect_tab(JsonObject const& tab) override
    {
        EXPECT_EQ(tab.get_integer<u64>("view"sv), 101u);
        return tab.get_string("url"sv) == "https://radio.example/listen?q=hidden-secret"sv;
    }
    virtual void release_meter(bool) override { ++releases; }
    virtual void request_levels(u64 frame, bool with_clock) override
    {
        ++frames;
        asks_for_clock = with_clock;
        if (gone)
            return source_lost(frame);
        if (hold) {
            held = frame;
            return;
        }
        deliver(frame);
    }
    u64 m_page;
};

}

TEST_CASE(visualizer_requires_a_gesture_and_paints_every_design)
{
    Test::HeadlessTestEnvironment environment { "TestEpochVisualizer"sv, 138 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    OwnPtr<Fixture> session;
    bool is_private = false;
    WebView::WebUI::add_application_page("visualizer"_string, "Visualizer"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            if (!session)
                session = make<Fixture>(page, is_private);
            session->receive(name, data); },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:visualizer"sv);
    run(*view, R"JS(
        await until(() => $("stage").dataset.design || !$("notice").hidden, "no design");
        expect($("notice").hidden, $("notice").textContent);
        expect($("stage").dataset.design === "orbit" && EpochViz.designs.length === 1, "lazy load");
        expect($("canvas")._epochView.glMounted, "missing GL");
        expect(!$("intro").hidden && $("source").hidden, "idle");
        for (const method of ["visualizer:list","visualizer:preview","visualizer:attach","visualizer:lyrics","visualizer:next","visualizer:sample",
                             "visualizer:look","visualizer:close","visualizer:float","visualizer:expand","visualizer:visit","visualizer:dismiss",
                             "visualizer:stage","visualizer:claim","visualizer:command","visualizer:discard","chat:state","spaces:list","docs:create"]) {
            let refused = false;
            try { await epoch.invoke(method, {owner:299, view:101, levels: Array(72).fill(100)}); } catch { refused = true; }
            expect(refused, "native action exposed " + method);
        }
        const t = $("canvas")._epochView.lastT;
        await sleep(220);
        expect(t === $("canvas")._epochView.lastT, "idle animation ran");
    )JS"sv);
    screenshot(*view, "visualizer.png"sv);
    VERIFY(session);
    EXPECT_EQ(session->lists, 0u);
    EXPECT_EQ(session->frames, 0u);
    session->active = true;
    run(*view, R"JS(
        $("choose").click();
        await until(() => $("picker").open, "source picker");
        expect($("tabs").children.length === 2 && !$("tabs").querySelector("img"),"tab filter or title");
    )JS"sv);
    screenshot(*view, "visualizer-picker.png"sv);
    run(*view, R"JS(
        $("tabs").firstElementChild.click();
        await until(() => $("canvas")._epochView.lastT > .11, "tab frames");
        expect($("title").textContent === "Night Drive · FM" && $("subtitle").textContent === "radio.example", "source");
    )JS"sv);
    EXPECT(session->frames > 1);
    EXPECT(!session->asks_for_clock);
    screenshot(*view, "visualizer-live.png"sv);
    session->active = false;
    run(*view, R"JS(
        let denied = false;
        try { await epoch.invoke("visualizer:lyrics", { text: "[00:00]No" }); } catch { denied = true; }
        expect(denied, "lyrics without activation");
    )JS"sv);
    session->active = true;
    run(*view, R"JS(
        document.dispatchEvent(new KeyboardEvent("keydown", {key:"ArrowDown", bubbles:true}));
        await until(() => EpochViz.getPalette().id === "mono", "next palette");
        document.dispatchEvent(new KeyboardEvent("keydown", {key:"ArrowUp", bubbles:true}));
        await until(() => EpochViz.getPalette().id === "epoch", "previous palette");
        $("lyrics").click();
        $("lrc").value = "No timing";
        $("applyLyrics").click();
        await until(() => !$("lyricsStatus").hidden && $("lyricsPanel").open, "untimed text accepted");
        $("lrc").value = "[00:00.50]<00:00.50>Along the <00:01.40>quiet coast\n[00:04.00]A window full of stars\n[00:09.00]<b>Safe</b>";
        $("applyLyrics").click();
        await until(() => !$("lyricsPanel").open && !$("caption").hidden && $("remaining").textContent === "quiet coast", "timed first line");
        expect($("sung").textContent === "Along the " && $("following").textContent === "A window full of stars", "lyrics");
    )JS"sv);
    EXPECT(session->asks_for_clock);
    screenshot(*view, "visualizer-lyrics.png"sv);
    run(*view, R"JS(
        $("lyrics").click();
        $("earlier").click();
        await until(() => $("delay").textContent === "-0.25s" && $("remaining").textContent === "", "offset");
        $("delay").click();
        await until(() => $("remaining").textContent === "quiet coast", "offset reset");
        $("lyricsPanel").close();
    )JS"sv);
    session->position = 9500;
    run(*view, R"JS(
        await until(() => $("sung").textContent === "<b>Safe</b>", "seek");
        expect(!$("caption").querySelector("b"), "lyrics markup");
    )JS"sv);
    session->position.clear();
    run(*view, R"JS(
        await until(() => $("caption").hidden && $("subtitle").textContent.includes("No playback time"), "no clock");
    )JS"sv);
    session->position = 4200;
    run(*view, R"JS(
        await until(() => $("sung").textContent === "A window full of stars", "seek back");
        $("lyrics").click();
        $("clearLyrics").click();
        await until(() => $("caption").hidden && !$("lrc").value && !$("lyricsPanel").open, "clear lyrics");
        await sleep(220);
        window.epochTestTransitions = [];
        document.addEventListener("visibilitychange", () => window.epochTestTransitions.push(document.visibilityState));
        window.addEventListener("error", event => window.epochTestTransitions.push(event.message));
        window.addEventListener("unhandledrejection", event => window.epochTestTransitions.push(String(event.reason)));
    )JS"sv);
    EXPECT(!session->asks_for_clock);
    auto wait = [](int ms) {
        bool done = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(ms), [&] { done = true; });
        timer->start();
        Core::EventLoop::current().spin_until([&] { return done; });
    };
    auto await_signal = [](auto&& ready) {
        bool expired = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(8), [&] { expired = true; });
        timer->start();
        Core::EventLoop::current().spin_until([&] { return ready() || expired; });
        return ready();
    };
    auto passes = Core::Environment::get("EPOCH_VIZ_CYCLES"sv).has_value() ? 12 : 3;
    for (int pass = 0; pass < passes; ++pass) {
        dbgln("Testing visualizer visibility transition {}", pass + 1);
        auto releases = session->releases;
        view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
        VERIFY(await_signal([&] { return session->releases > releases; }));
        auto frames = session->frames;
        wait(pass == 0 ? 450 : 120);
        EXPECT_EQ(session->frames, frames);
        session->hold = true;
        session->held = 0;
        view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
        // On resume, WebContent remounts the scene. The duplicate request must
        // run after its first level request is in flight, or the test itself
        // becomes the held request and can never receive its own reply.
        if (!await_signal([&] { return session->held != 0; })) {
            Utf16String diagnostic;
            view->on_title_change = [&](Utf16String const& title) { diagnostic = title; };
            view->run_javascript(R"JS(
                document.title = JSON.stringify({ transitions:window.epochTestTransitions, state:document.visibilityState,
                    notice:document.getElementById("notice").textContent,
                    transport:document.getElementById("freeze").title,
                    track:document.getElementById("subtitle").textContent,
                    design:document.getElementById("canvas")._epochView.design?.id });
            )JS"_string);
            (void)await_signal([&] { return !diagnostic.is_empty(); });
            view->on_title_change = {};
            dbgln("No frame after resuming: {}", diagnostic);
            FAIL("Animation stalled on resume");
            return;
        }
        wait(140);
        EXPECT_EQ(session->frames, frames + 1);
        if (pass + 1 < passes) {
            session->hold = false;
            session->deliver(session->held);
            VERIFY(await_signal([&] { return session->frames >= frames + 3; }));
        }
    }
    run(*view, R"JS(
        const result = await epoch.invoke("visualizer:next", {levels:[1,2], reduce:true});
        expect(result.skip, "duplicated native request");
        $("freeze").click();
        await until(() => $("subtitle").textContent.includes("Paused"), "pause");
        window.heldTime = $("canvas")._epochView.lastT;
    )JS"sv);
    session->deliver(session->held);
    session->hold = false;
    session->gone = true;
    run(*view, R"JS(
        await sleep(130);
        expect(window.heldTime === $("canvas")._epochView.lastT, "stale frame");
        $("freeze").click();
        await until(() => $("notice").textContent.includes("changed") && !$("intro").hidden, "tab closed");
        $("preview").click();
        await until(() => $("canvas")._epochView.lastT > .05 && $("subtitle").textContent === "Silent", "preview");
        expect($("lyrics").hidden && $("caption").hidden && !$("lrc").value, "lyrics leaked to preview");
        $("calm").click();
        $("palettes").children[3].click();
        $("intensity").value = "125";
        $("intensity").dispatchEvent(new Event("change"));
        await until(() => $("amount").textContent === "125%", "intensity");
        $("design").click();
        await until(() => $("gallery").open, "gallery");
    )JS"sv);
    screenshot(*view, "visualizer-designs.png"sv);
    view->reset_viewport_size({ 720, 435 });
    auto sample = R"JS(
        const current = $("canvas")._epochView;
        const id = $("stage").dataset.design;
        const t = current.lastT;
        await until(() => current.lastT > t || !$("notice").hidden, id + " stalled");
        expect($("notice").hidden, id + " " + $("notice").textContent);
        expect(current.glMounted && !current.needsFallback && current.inst, id + " did not mount");
        const gl = EpochVizGL.gl, w = gl.drawingBufferWidth, h = gl.drawingBufferHeight;
        expect(w * h <= 1452000 && w * h > 20000, id + " canvas dimensions");
        const pixels = new Uint8Array(w*h*4);
        gl.readPixels(0,0,w,h,gl.RGBA,gl.UNSIGNED_BYTE,pixels);
        let bright = 0, min = 255, max = 0;
        for (let i=0;i<pixels.length;i+=40) {
            const v=Math.max(pixels[i],pixels[i+1],pixels[i+2]);
            max=Math.max(max,v);
            min=Math.min(min,v);
            if (v>32) ++bright;
        }
        expect(max - min > 16 && bright > 15, id + " blank: " + min + "-" + max + " bright " + bright);
        expect(gl.getError() === gl.NO_ERROR, id + " GL error");
    )JS"sv;
    for (size_t i = 0; i < 10; ++i) {
        dbgln("Checking scene {}", i);
        run(*view, MUST(String::formatted(R"JS(
            if (!$("gallery").open) $("design").click();
            const b = $("designs").children[{}];
            b.click();
            await until(() => $("stage").dataset.design === b.value || !$("notice").hidden, b.value + " failed to load");
            {}
        )JS",
                       i, sample)));
    }
    view->reset_viewport_size({ 390, 740 });
    run(*view, R"JS(
        $("stop").click();
        await sleep(330);
        expect(!$("intro").hidden && $("source").hidden && EpochViz.designs.length === 10, "stop");
        for (const id of ["controls","intro","fullscreen"]) {
            const r = $(id).getBoundingClientRect();
            expect(r.left >= 0 && r.right <= innerWidth && r.bottom <= innerHeight, id + " overflow");
        }
        $("palettes").children[3].click();
        await until(() => $("palettes").children[3].getAttribute("aria-pressed") === "true", "palette");
    )JS"sv);
    screenshot(*view, "visualizer-narrow.png"sv);
    load(*view, "about:blank"sv);
    load(*view, "about:visualizer"sv);
    run(*view, R"JS(
        await until(() => $("stage").dataset.design === "vinyl", "saved choice");
        expect(EpochViz.getPalette().id === "ice" && $("source").hidden && $("title").textContent === "", "only appearance saved");
    )JS"sv);
    load(*view, "about:blank"sv);
    is_private = true;
    load(*view, "about:visualizer"sv);
    run(*view, R"JS(
        await until(() => $("notice").textContent.includes("private windows"), "private denial");
        expect($("intro").hidden && $("controls").hidden && !EpochViz.designs.length, "private sources");
    )JS"sv);
    EXPECT_EQ(session->lists, 0u);
}
