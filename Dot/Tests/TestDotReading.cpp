/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "PageTest.h"
#include <AK/JsonArray.h>
#include <LibWebCommon/WebView/PageInfo.h>

using namespace Dot::TestPage;

TEST_CASE(capture_uses_the_rendered_top_level_article_only)
{
    Test::HeadlessTestEnvironment environment { "TestDotCapture"sv };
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
    view->request_internal_page_info(WebView::PageInfoType::DotArticle)->when_resolved([&](String const& text) { capture = text; });
    Core::EventLoop::current().spin_until([&] { return capture.has_value(); });
    EXPECT(capture->contains("Sea anemones move slowly."sv));
    EXPECT(capture->contains("Second paragraph"sv));
    EXPECT(!capture->contains("private-"sv));
    EXPECT(MUST(JsonValue::from_string(*capture)).as_object().get_bool("sensitive"sv).value_or(false));
    EXPECT(capture->contains("Inside the tide pool"sv));
}

TEST_CASE(reading_list_is_a_scoped_offline_page)
{
    Test::HeadlessTestEnvironment environment { "TestDotReading"sv, 95 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    bool is_private = false;
    WebView::WebUI::add_application_page("reading-list"_string, "Reading list"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 id, String name, JsonValue data) {
            Dot::dispatch_reading_message(name, data, is_private, [id](auto const& reply_name, auto const& reply_data) {
                if (auto* ui = WebView::ApplicationWebUI::find(id))
                    ui->send_to_page(reply_name, reply_data);
            });
        },
        .on_close = {},
    });
    auto view = make_view();
    load(*view, "about:reading-list"sv);
    run(*view, R"(
        await until(() => !$("blank").hidden, "empty state");
        expect($("emptyTitle").textContent === "Nothing saved yet", "wrong empty state");
        for (const method of ["docs:list", "reading:capture", "reading:clip", "reading:preview", "import:find"]) {
            let refused = false;
            try { await dot.invoke(method, {}); } catch { refused = true; }
            expect(refused, "private method exposed " + method);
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
        auto reply = Dot::answer("reading:capture"sv, move(payload));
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
    }
    view->reset_viewport_size({ 1280, 820 });
    is_private = true;
    load(*view, "about:reading-list"sv);
    run(*view, R"(
        await until(() => $("emptyTitle").textContent.includes("private windows"), "private page");
        expect(!$("rows").textContent.includes("tides"), "leaked private records");
    )"sv);
}
