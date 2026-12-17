/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/JsonArray.h>
#include <Epoch/PageRead.h>
#include <Epoch/SpeechBridge.h>
#include <LibWebCommon/WebView/PageInfo.h>

using namespace Epoch::TestPage;

namespace {

struct TestAudio {
    Function<void(bool)> done;
    String text;
    u32 rate { 0 };

    void finish()
    {
        auto complete = move(done);
        VERIFY(complete);
        complete(true);
    }
};

class FixtureVoice final : public Epoch::Voice {
public:
    explicit FixtureVoice(TestAudio& audio)
        : m_audio(audio)
    {
    }

    virtual bool speak(String const& text, u32 rate, Function<void(bool)> done) override
    {
        m_audio = { move(done), text, rate };
        return true;
    }
    virtual void stop() override { m_audio = {}; }

private:
    TestAudio& m_audio;
};

}

#if defined(AK_OS_MACOS)
TEST_CASE(system_voice_writes_real_pcm_without_speakers)
{
    auto frames = Epoch::run_silent_speech_test();
    outln("Local speech rendered {} frames to memory", frames);
    EXPECT(frames > 1000);
}
#endif

TEST_CASE(capture_uses_the_rendered_top_level_article_only)
{
    Test::HeadlessTestEnvironment environment { "TestEpochCapture"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    view->load_html(R"HTML(<!doctype html>
        <nav>private-nav</nav><article>
        <h1>Inside the tide pool</h1>
        <p>Sea anemones <b>move</b> slowly.</p>
        <p>Second paragraph. <span style="display:none">private-hidden</span></p>
        <p style="opacity:0">private-opacity</p><p style="visibility:hidden">private-style</p>
        <p aria-hidden="true">private-aria</p>
        <div contenteditable>private-draft</div><textarea>private-field</textarea>
        <input value="private-input"><form><label>private-label</label><input type=password value="private-password"></form>
        <script>window.marker="private-script"</script></article><footer>private-footer</footer>
    )HTML"sv);
    Core::EventLoop::current().spin_until([&] { return loaded; });
    Optional<String> capture;
    view->request_internal_page_info(WebView::PageInfoType::EpochArticle)->when_resolved([&](String const& text) { capture = text; });
    Core::EventLoop::current().spin_until([&] { return capture.has_value(); });
    EXPECT(capture->contains("Sea anemones move slowly."sv));
    EXPECT(capture->contains("Second paragraph"sv));
    EXPECT(!capture->contains("private-"sv));
    EXPECT(MUST(JsonValue::from_string(*capture)).as_object().get_bool("sensitive"sv).value_or(false));
    EXPECT(capture->contains("Inside the tide pool"sv));
}

TEST_CASE(outline_scrolls_only_to_the_original_visible_heading_and_document)
{
    Test::HeadlessTestEnvironment environment { "TestEpochOutline"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view();
    auto load_page = [&] {
        bool loaded = false;
        view->on_load_finish = [&](auto const&) { loaded = true; };
        view->load_html(R"HTML(<!doctype html><meta charset="utf-8"><title>Field notes</title>
            <h1>Coastal paths</h1>
            <div style="opacity:0"><h1>private-faded</h1></div>
            <h2 hidden>private-hidden</h2><form><h3>private-field</h3></form>
            <h2 aria-hidden="true">private-aria</h2><div contenteditable><h3>private-edit</h3></div>
            <div style="height:1400px"></div>
            <h2 id="reef">Life <em>along</em> the reef<span style="display:none">private-extra</span></h2>
            <div style="height:1400px"></div><h3>Sand and rock</h3>
            <div style="height:1400px"></div>)HTML"sv);
        Core::EventLoop::current().spin_until([&] { return loaded; });
        view->on_load_finish = {};
    };
    auto outline = [&](ByteString command) {
        Optional<String> answer;
        view->request_internal_page_info(WebView::PageInfoType::EpochPageTool, move(command))->when_resolved([&](String const& result) { answer = result; });
        Core::EventLoop::current().spin_until([&] { return answer.has_value(); });
        return answer.release_value();
    };
    load_page();
    auto result = outline("read");
    EXPECT(!result.contains("private-"sv));
    auto page = MUST(JsonValue::from_string(result)).as_object();
    auto entries = page.get_array("headings"sv);
    VERIFY(entries.has_value() && entries->size() == 3);
    auto target = entries->at(1).as_object();
    EXPECT_EQ(target.get_string("text"sv).value(), "Life along the reef"sv);
    target.set("doc"sv, page.get_integer<i64>("doc"sv).value());
    target.set("url"sv, page.get_string("url"sv).value());
    auto action = target.serialized().to_byte_string();
    EXPECT_EQ(outline(action), "ok"sv);
    run(*view, "await until(() => scrollY > 1300 && Math.abs($('reef').getBoundingClientRect().top) < 3, 'scrolled to the chosen heading');"sv);
    auto position = MUST(JsonValue::from_string(outline("position"))).as_object();
    EXPECT(position.get_integer<int>("y"sv).value_or(0) > 1300);
    auto headings = page;
    headings.set("url"sv, "https://example.test/guide"_string);
    auto menu = Epoch::answer("outline:menu"sv, move(headings));
    VERIFY(menu.has_value() && menu->is_array());
    EXPECT_EQ(menu->as_array().size(), 3u);
    EXPECT(!position.has("headings"sv));
    run(*view, "$('reef').textContent = 'Now a different topic'; scrollTo(0,0); await until(() => scrollY === 0, 'back to top');"sv);
    EXPECT_NE(outline(action), "ok"sv);
    run(*view, "expect(scrollY === 0, 'stale text cannot scroll the page');"sv);
    Epoch::PageRead pending(*view);
    EXPECT(pending.matches(view.ptr()));
    EXPECT(!pending.matches(nullptr));
    load_page();
    EXPECT_EQ(view->url(), pending.url);
    EXPECT_EQ(view->view_id(), pending.view_id);
    EXPECT(!pending.matches(view.ptr()));
    EXPECT(Epoch::PageRead(*view).matches(view.ptr()));
    EXPECT_NE(outline(action), "ok"sv);
    run(*view, "expect(scrollY === 0, 'stale document cannot scroll a replacement');"sv);
}

TEST_CASE(watch_projection_keeps_geometry_separate_from_selected_text)
{
    Test::HeadlessTestEnvironment environment { "TestEpochWatchProjection"sv };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view();
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    view->load_html(R"HTML(<!doctype html><meta charset="utf-8"><title>Fresh board</title>
        <main id="deck"><section id="row"><p>Water height</p>
        <div id="level" style="position:absolute;left:100px;top:200px;width:180px;height:60px;pointer-events:none"><span>1</span><span>2</span>.8 m</div></section>
        <form><span id="form-value">Not a reading</span></form>
        <div contenteditable><span id="editable">Notes</span></div>
        <div class="checkout"><b id="money">Payment</b></div>
        <div style="opacity:0" id="faded">Not shown</div>
        <div hidden id="hidden">Omitted</div>
        <div style="position:absolute;top:1050px" id="offscreen">Off screen</div>
        <script>window.clicks=0; document.onclick=() => ++clicks;</script></main>)HTML"sv);
    Core::EventLoop::current().spin_until([&] { return loaded; });
    view->on_load_finish = {};
    auto tool = [&](ByteString command) {
        Optional<String> answer;
        view->request_internal_page_info(WebView::PageInfoType::EpochPageTool, move(command))->when_resolved([&](String const& result) { answer = result; });
        Core::EventLoop::current().spin_until([&] { return answer.has_value(); });
        return answer.release_value();
    };
    auto map = tool(R"(watch:{"mode":"map"})");
    EXPECT(!map.contains("Water"sv) && !map.contains("level"sv) && !map.contains("12.8"sv));
    auto projection = MUST(JsonValue::from_string(map));
    auto boxes = projection.as_object().get_array("boxes"sv);
    VERIFY(boxes.has_value());
    EXPECT_EQ(boxes->size(), 2u);
    String ticket;
    for (auto const& box : boxes->values()) {
        if (box.as_array().at(0).as_integer<int>() == 100)
            ticket = box.as_array().at(4).as_string();
    }
    VERIFY(!ticket.is_empty());
    auto choose = ByteString::formatted(R"(watch:{{"mode":"choose","ticket":"{}"}})", ticket);
    auto value = tool(choose);
    auto result = MUST(JsonValue::from_string(value)).as_object();
    EXPECT_EQ(result.get_string("value"sv).value(), "12.8 m"sv);
    EXPECT(!value.contains("Water"sv) && !value.contains("level"sv) && !value.contains("deck"sv));
    auto check = ByteString::formatted(R"(watch:{{"mode":"check","locator":{}}})", result.get_object("locator"sv).value().serialized());
    run(*view, "$('level').textContent = '13.3 m'; $('level').style.top='1200px';"sv);
    EXPECT(tool(choose).is_empty());
    EXPECT_EQ(tool(check), R"({"value":"13.3 m"})"sv);
    run(*view, "$('level').textContent = '13.3 kg';"sv);
    EXPECT(tool(check).is_empty());
    run(*view, "$('level').textContent = '14 m'; $('row').insertAdjacentHTML('beforeend', '<input autocomplete=\"section-confirm one-time-code\">');"sv);
    EXPECT(tool(check).is_empty());
    run(*view, "expect(clicks === 0, 'page received an event');"sv);
}

TEST_CASE(reading_list_is_a_scoped_offline_page)
{
    Test::HeadlessTestEnvironment environment { "TestEpochReading"sv, 95 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    bool is_private = false;
    bool activated = false;
    TestAudio audio;
    OwnPtr<Epoch::SpeechBridge> session;
    WebView::WebUI::add_application_page("reading-list"_string, "Reading list"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 id, String name, JsonValue data) {
            if (!session) {
                session = make<Epoch::SpeechBridge>(id, is_private, make<FixtureVoice>(audio), [&] { return activated; }, [id](auto const& reply_name, JsonValue const& reply_data) {
                    if (reply_name == "epoch:event"sv && reply_data.as_object().get_string("event"sv) == "reading:voice"sv) {
                        auto state = reply_data.as_object().get_object("data"sv);
                        EXPECT(!state->has("text"sv) && !state->has("token"sv));
                    }
                    if (auto* ui = WebView::ApplicationWebUI::find(id))
                        ui->send_to_page(reply_name, reply_data);
                });
            }
            session->receive(name, data);
        },
        .on_close = [&](u64) { session.clear(); },
    });
    auto view = make_view();
    load(*view, "about:reading-list"sv);
    run(*view, R"(
        await until(() => !$("blank").hidden, "empty state");
        expect($("emptyTitle").textContent === "Nothing saved yet", "wrong empty state");
        for (const method of ["docs:list", "reading:capture", "reading:clip", "reading:preview", "reading:audio", "import:find"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "private method exposed " + method);
        }
        for (const action of ["play", "queue", "redeem", "issue", "finish"]) {
            let refused = false;
            try { await epoch.invoke("reading:player", { action, ticket:"fake" }); } catch { refused = true; }
            expect(refused, "untrusted playback " + action);
        }
    )"sv);

    auto add = [](String host, String title, String opening) {
        auto url = MUST(String::formatted("https://{}/ocean", host));
        JsonObject payload;
        payload.set("url"sv, url);
        payload.set("title"sv, title);
        JsonObject capture;
        capture.set("url"sv, url);
        auto blocks = MUST(JsonValue::from_string(R"JSON([
            [2,"text","At low tide, the Atlantic slips away from the headland. A lacework of channels opens between the rocks, each one holding a different version of the sea."],
            [2,"heading","A miniature coastline"],
            [2,"text","On the highest ledges the pools warm quickly. The sea anemones close, gathering their tentacles into the tiny red knots you see in the shallows."],
            [2,"quote","Come back in six hours and every boundary will have moved."],
            [2,"text","There are whole forests below the ripples. Kneel down and wait for your shadow to stop moving. The first thing to reappear is usually a shrimp."],
            [2,"text","Two blennies keep their distance under a blade of kelp. In the clear water they look suspended over the sand."],
            [2,"heading","Between the waves"],
            [2,"text","By the time the sun clears the old watchtower the water has reached the edge of the path again. A new pattern will be waiting tomorrow."],
            [2,"text","<img src=x onerror=alert(1)>"]
        ])JSON"sv));
        JsonArray initial;
        initial.must_append(2);
        initial.must_append("text"_string);
        initial.must_append(move(opening));
        blocks.as_array().set(0, move(initial));
        capture.set("blocks"sv, move(blocks));
        payload.set("capture"sv, capture.serialized());
        auto reply = Epoch::answer("reading:capture"sv, move(payload));
        VERIFY(reply.has_value() && reply->as_object().get_bool("ok"sv).value_or(false));
        return String { reply->as_object().get_string("id"sv).value() };
    };
    add("fieldjournal.test"_string, "Mapping a forest by sound"_string, "At sunrise, a grid of microphones begins to pick up the first calls."_string);
    add("observatory.test"_string, "The colours of a winter sky"_string, "A long exposure brings out a band of pale green above the harbour."_string);
    auto id = add("shoreline.test"_string, "The small world between tides"_string, "At low tide, the Atlantic slips away from the headland. A lacework of channels opens between the rocks, each one holding a different version of the sea."_string);
    load(*view, MUST(String::formatted("about:reading-list?id={}", id)));
    run(*view, R"(
        await until(() => !$("reader").hidden && $("rows").children.length === 3, "articles missing");
        expect(!$("body").querySelector("img"), "article markup was executed");
        $("toggle").click();
        await sleep(100);
        const range = new Range(), text = $("body").firstChild.firstChild;
        range.setStart(text, 13); range.setEnd(text, text.data.indexOf("."));
        getSelection().removeAllRanges(); getSelection().addRange(range);
        await until(() => !$("highlight").hidden, "selection control missing");
        $("highlight").click();
        await until(() => CSS.highlights.get("passages")?.size === 1, "highlight missing");
        $("type").click(); document.querySelector("button[data-tone=dark]").click();
        await until(() => document.documentElement.dataset.tone === "dark", "dark mode");
        $("type").click();
    )"sv);
    screenshot(*view, "reading-dark.png"sv);
    activated = true;
    run(*view, R"(
        $("speak").click();
        await until(() => !$("player").hidden && $("voiceState").textContent === "Listening", "playback controls");
    )"sv);
    EXPECT_EQ(audio.text, "The small world between tides"sv);
    audio.finish();
    EXPECT(audio.text.bytes_as_string_view().starts_with("At low tide"sv));
    run(*view, R"(
        await until(() => $("phrase").textContent.startsWith("2 / ") && CSS.highlights.get("speech")?.size === 1, "spoken passage");
        expect(CSS.highlights.get("passages")?.size === 1, "playback erased a saved highlight");
        $("speed").click();
        await until(() => $("speed").textContent === "1.25×", "speed");
    )"sv);
    EXPECT_EQ(audio.rate, 125u);
    screenshot(*view, "listening.png"sv);
    run(*view, R"(
        $("pause").click();
        await until(() => $("voiceState").textContent === "Paused", "pause");
        $("advance").click();
        await until(() => $("phrase").textContent.startsWith("3 / "), "forward");
    )"sv);
    EXPECT(!audio.done);
    run(*view, R"(
        $("pause").click();
        await until(() => $("voiceState").textContent === "Listening", "resume");
        $("backward").click();
        await until(() => $("phrase").textContent.startsWith("2 / "), "back");
        $("stop").click();
        await until(() => $("player").hidden && !CSS.highlights.has("speech"), "stop");
    )"sv);
    EXPECT(!audio.done);
    run(*view, R"(
        $("read").click();
        await until(() => $("read").textContent === "Mark unread", "read state");
        $("options").click(); $("highlightsNote").click();
        await until(() => $("notice").querySelector("a")?.href.includes("about:notes?id="), "note was not created");
        $("search").value = "microphones"; $("search").dispatchEvent(new Event("input"));
        await until(() => $("rows").children.length === 1 && $("rows").textContent.includes("forest"), "search");
        $("search").value = ""; document.querySelector("[data-filter=highlights]").click();
        await until(() => $("rows").children.length === 1 && $("rows").textContent.includes("tides"), "highlight filter");
        $("type").click(); document.querySelector("button[data-tone=paper]").click();
        await until(() => document.documentElement.dataset.tone === "paper", "paper mode");
        $("type").click(); $("toggle").click(); $("notice").hidden = true;
    )"sv);
    screenshot(*view, "reading-paper.png"sv);
    {
        view->reset_viewport_size({ 390, 740 });
        load(*view, "about:blank"sv);
        load(*view, MUST(String::formatted("about:reading-list?id={}", id)));
        run(*view, R"(
            await until(() => !$("reader").hidden && CSS.highlights.get("passages")?.size === 1, "narrow reader");
            expect(document.documentElement.dataset.tone === "paper", "lost reading preferences");
            expect(innerWidth === 390 && $("reader").scrollWidth <= $("reader").clientWidth && $("toolbar").scrollWidth <= 390, "horizontal overflow");
        )"sv);
        screenshot(*view, "reading-narrow.png"sv);
        run(*view, R"(
            $("toggle").click();
            $("listen").click();
            await until(() => !$("player").hidden && !$("skip").hidden, "queue");
            expect($("player").scrollWidth <= 390 && $("toolbar").scrollWidth <= 390, "player overflow");
        )"sv);
        screenshot(*view, "listen-narrow.png"sv);
        auto first = audio.text;
        EXPECT(!first.is_empty());
        run(*view, R"(
            $("skip").click();
            await until(() => $("skip").hidden, "skip article");
        )"sv);
        EXPECT_NE(audio.text, first);
        EXPECT(audio.done);
        load(*view, "about:blank"sv);
        EXPECT(!audio.done);
    }
    activated = false;
    JsonObject request;
    request.set("action"sv, "issue"_string);
    auto answer = Epoch::answer("reading:audio"sv, move(request));
    auto ticket = answer->as_object().get_string("ticket"sv).value();
    auto address = MUST(String::formatted("about:reading-list#listen={}", ticket));
    load(*view, address);
    run(*view, R"(
        await until(() => !$("player").hidden && !$("skip").hidden, "trusted queue ticket");
        expect($("unread").textContent === "2", "skipped article was marked read");
    )"sv);
    EXPECT(audio.done);
    load(*view, "about:blank"sv);
    EXPECT(!audio.done);
    load(*view, address);
    run(*view, R"(
        // A rejected ticket also opens the first saved article. Wait for its
        // title change before using the title to signal the test result.
        await until(() => $("notice").textContent.includes("expired") && !$("reader").hidden, "ticket reuse");
        expect($("player").hidden, "replayed speech");
    )"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 1280, 820 });
    is_private = true;
    load(*view, "about:reading-list"sv);
    run(*view, R"(
        await until(() => $("emptyTitle").textContent.includes("private windows"), "private page");
        expect(!$("rows").textContent.includes("tides"), "leaked private records");
        let refused = false;
        try { await epoch.invoke("reading:player", {action:"queue"}); } catch { refused = true; }
        expect(refused, "private playback");
    )"sv);
}
