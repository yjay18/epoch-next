/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <Epoch/Tour.h>
#include <LibCore/Timer.h>

using namespace Epoch::TestPage;

TEST_CASE(tour_runs_bundled_examples_with_no_access_to_the_profile)
{
    Test::HeadlessTestEnvironment environment { "TestEpochTour"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    bool is_private = false;
    WebView::WebUI::add_application_page("tour"_string, "Epoch Next tour"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            Epoch::dispatch_reference_message(Epoch::Reference::Tour, name, data, is_private, [page](String const& message, JsonValue const& payload) {
                if (auto* ui = WebView::ApplicationWebUI::find(page))
                    ui->send_to_page(message, payload);
            });
        },
        .on_close = {},
    });
    auto view = make_view();
    load(*view, "about:welcome"sv);
    run(*view, R"JS(
        await until(() => !$("start-browsing").disabled && !$("take-tour").disabled, "welcome choices");
        expect($("take-tour").type === "button" && $("start-browsing").type === "submit", "default first run action");
    )JS"sv);
    screenshot(*view, "tour-welcome.png"sv);
    auto complete = [&](StringView button) {
        bool timeout = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(12), [&] { timeout = true; });
        String result;
        view->on_load_finish = [&](auto const& url) { result = url.serialize(); };
        timer->start();
        view->run_javascript(MUST(String::formatted("document.getElementById('{}').click()", button)));
        Core::EventLoop::current().spin_until([&] { return timeout || !result.is_empty(); });
        timer->stop();
        view->on_load_finish = {};
        EXPECT(!timeout);
        return result;
    };
    auto destination = complete("take-tour"sv);
    EXPECT_EQ(destination, "about:tour"sv);
    if (destination != "about:tour"sv)
        load(*view, "about:tour"sv);
    run(*view, R"JS(
        await until(() => $("nextLabel").textContent === "Take the tour", "initial guide");
        expect($("previous").hidden && $("chapters").children.length === 5, "guide start");
        const ids = [...document.querySelectorAll("[id]")].map(e => e.id);
        expect(new Set(ids).size === ids.length, "duplicate control ID");
        expect([...document.links].every(link => link.protocol === "about:"), "external navigation");
        for (const method of ["chat:enable","chat:send","reading:save","setEpochSettings","docs:list","bar:tools:run","research:run","import:preview","looks:get"]) {
            let refused = false;
            try { await epoch.invoke(method, {}); } catch { refused = true; }
            expect(refused, "tour can access profile " + method);
        }
        expect($("next").getBoundingClientRect().bottom < innerHeight, "start clipped");
    )JS"sv);
    screenshot(*view, "tour.png"sv);
    run(*view, R"JS(
        $("next").click();
        await until(() => !$("commands").hidden && $("matches").textContent.includes("/reader"), "bar");
        expect(!$("matches").querySelector("a"), "practice tool navigates");
        $("command").value = "/split";
        $("command").dispatchEvent(new Event("input"));
        await until(() => $("matches").textContent.includes("Split with another tab"), "live command search");
        $("matches").querySelector("button").click();
        await until(() => $("command").value === "/split", "fill command");
        expect(location.href === "about:tour", "command escaped practice");
        $("command").value = "/read";
        $("command").dispatchEvent(new Event("input"));
        await until(() => $("matches").children.length >= 2 && $("matches").textContent.includes("/reader"), "commands restored");
    )JS"sv);
    screenshot(*view, "tour-commands.png"sv);
    run(*view, R"JS(
        $("next").click();
        await until(() => $("sample").textContent.includes("Morning light"), "practice article");
        expect(!$("sample").textContent.includes("Subscribe"), "article filter");
        $("mark").click();
        await until(() => $("sample").querySelector("mark"), "suggested passage");
        expect($("sample").querySelector("mark").textContent === "Morning light is gentle.", "anchored highlight");
        $("mark").click();
        await until(() => !$("sample").querySelector("mark"), "remove");
        const block = $("sample").querySelector('p[data-index="1"]').firstChild;
        const range = document.createRange();
        const at = block.textContent.indexOf("sunlight");
        range.setStart(block, at);
        range.setEnd(block, at+8);
        getSelection().removeAllRanges();
        getSelection().addRange(range);
        await until(() => $("markLabel").textContent === "Highlight", "selection");
        $("mark").click();
        await until(() => $("sample").querySelector("mark")?.textContent === "sunlight", "selection anchored");
        $("theme").click();
        expect($("sample").classList.contains("paper"), "paper style");
    )JS"sv);
    screenshot(*view, "tour-reader.png"sv);
    run(*view, R"JS(
        $("next").click();
        await until(() => $("columns").children.length === 2, "comparison");
        expect($("columns").querySelectorAll("mark").length >= 4, "term marks");
        $("topic").value = "<img onerror=alert(1)>";
        $("topic").dispatchEvent(new Event("input"));
        await until(() => $("columns").querySelectorAll(".empty").length === 2, "no invented matches");
        expect(!document.querySelector("img"),"query HTML executed");
        document.querySelectorAll(".topics button")[1].click();
        await until(() => $("columns").querySelectorAll("mark").length >= 2 && $("columns").textContent.includes("mint"), "topic");
    )JS"sv);
    screenshot(*view, "tour-compare.png"sv);
    run(*view, R"JS(
        $("next").click();
        await until(() => !$("finish").hidden && !$("done").hidden, "last chapter");
        expect($("finish").querySelectorAll("a").length === 3 && $("done").href==="about:newtab","regular choices");
    )JS"sv);
    screenshot(*view, "tour-finish.png"sv);
    run(*view, R"JS(
        $("previous").click();
        await until(() => !$("compare").hidden, "go back");
        $("chapters").children[2].click();
        await until(() => !$("reader").hidden, "jump to reader");
        expect(!$("sample").querySelector("mark"), "practice highlight persisted");
    )JS"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 390, 740 });
    is_private = true;
    load(*view, "about:tour"sv);
    run(*view, R"JS(
        await until(() => $("nextLabel").textContent === "Take the tour", "private guide");
        expect($("next").getBoundingClientRect().bottom < innerHeight && document.documentElement.scrollWidth <= innerWidth,"narrow guide");
        const info = await epoch.invoke("tour:practice", { private:false, step:4 });
        expect(info.private && info.intro.includes("regular window"),"private state replaced by page");
    )JS"sv);
    screenshot(*view, "tour-narrow.png"sv);
    run(*view, R"JS(
        for (const id of ["commands","reader","compare"]) {
            $("next").click();
            await until(() => !$(id).hidden, id);
            expect(document.documentElement.scrollWidth <= innerWidth, "narrow overflow " + id);
        }
        expect($("next").getBoundingClientRect().bottom <= innerHeight,"compare next clipped");
    )JS"sv);
    screenshot(*view, "tour-compare-narrow.png"sv);
    run(*view, R"JS(
        $("next").click();
        await until(() => !$("done").hidden, "private complete");
        expect($("finish").hidden && $("description").textContent.includes("regular window"), "private setup");
    )JS"sv);
    is_private = false;
    load(*view, "about:welcome"sv);
    run(*view, R"JS(
        await until(() => !$("start-browsing").disabled, "welcome ready");
    )JS"sv);
    auto home = complete("start-browsing"sv);
    EXPECT(home.bytes_as_string_view().starts_with("about:newtab"sv));
}
