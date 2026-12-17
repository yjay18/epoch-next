/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "PageTest.h"
#include <AK/AnyOf.h>
#include <Epoch/Tour.h>

using namespace Epoch::TestPage;

TEST_CASE(about_epoch_shows_the_answer_of_epochs_rust_core)
{
    Test::HeadlessTestEnvironment environment { "TestEpochPage"sv, 85 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    auto expected = Epoch::answer("hello"sv);
    VERIFY(expected.has_value() && expected->is_string());
    bool is_private = false;
    WebView::WebUI::add_application_page("dot"_string, {});
    WebView::WebUI::add_application_page("epoch"_string, "Epoch Next"_string);
    EXPECT(WebView::WebUI::page_for_host("dot"sv).has_value());
    EXPECT(any_of(WebView::WebUI::pages(), [](auto const& page) { return page.host == "epoch"sv; }));
    EXPECT(!any_of(WebView::WebUI::pages(), [](auto const& page) { return page.host == "dot"sv; }));
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 page, String name, JsonValue data) {
            Epoch::dispatch_reference_message(Epoch::Reference::Guide, name, data, is_private, [page](String const& message, JsonValue const& payload) {
                if (auto* ui = WebView::ApplicationWebUI::find(page))
                    ui->send_to_page(message, payload);
            });
        },
        .on_close = {},
    });

    auto view = make_view();
    load(*view, "about:dot"sv);
    run(*view, R"JS(
        await until(() => !$("query").disabled, "legacy guide handshake");
        expect($("settings").href === "about:epoch-settings", "canonical settings link");
    )JS"sv);
    load(*view, "about:epoch"sv);
    run(*view, R"JS(
        await until(() => !$("query").disabled, "guide handshake");
        expect($("answer").textContent.startsWith("Epoch Next core"), "missing version");
        expect(!$("walkthroughs").hidden && $("list").hidden, "initial chapter");
        expect($("walkthroughs").querySelectorAll("details").length === 7, "walkthroughs");
        expect([...document.links].every(a => a.protocol === "about:" && !a.href.includes("?")), "external link or active command");
        const ids = [...document.querySelectorAll("[id]")].map(e => e.id);
        expect(new Set(ids).size === ids.length, "duplicate id");
        expect($("query").getBoundingClientRect().bottom < innerHeight, "search offscreen");
        expect(document.documentElement.scrollWidth <= innerWidth, "desktop overflow");
        for (const method of ["chat:enable","setEpochSettings","docs:list","bar:tools:run","bar:tools:star","reading:list","tour:practice","research:run","import:preview","looks:get"]) {
            let refused = false;
            try { await epoch.invoke(method, {command:"/close",private:false}); } catch { refused = true; }
            expect(refused, "guide can call " + method);
        }
    )JS"sv);
    screenshot(*view, "guide.png"sv);
    Optional<size_t> matches;
    view->on_find_in_page = [&](size_t, Optional<size_t> const& total) { matches = total.value_or(0); };
    view->find_in_page(Utf16String::from_utf8(expected->as_string()));
    Core::EventLoop::current().spin_until([&] { return matches.has_value(); });
    EXPECT_EQ(matches.value(), 1u);
    view->on_find_in_page = {};
    view->find_in_page_end();
    run(*view, "scrollTo(0,0)"sv);
    run(*view, R"JS(
        const chapters = $("walkthroughs").querySelectorAll("details");
        chapters[2].querySelector("summary").click();
        await until(() => chapters[2].open, "open a lesson");
        expect(chapters[2].textContent.includes("/lab sum Trips by Station"), "lab example");
        document.dispatchEvent(new KeyboardEvent("keydown",{key:"/"}));
        expect(document.activeElement === $("query"), "slash to focus search");
        window.searchFor = value => {
            $("query").value = value;
            $("query").dispatchEvent(new Event("input"));
        };
        searchFor("sleep");
        searchFor("/ViZ");
        await until(() => !$("list").hidden && $("rows").textContent.includes("/viz pip vinyl"), "alias and example");
        expect($("rows").firstElementChild.querySelector("code").textContent === "/visualizer", "alias ranking");
        expect($("rows").querySelector("a").href === "about:visualizer", "link to local page");
        expect(location.href === "about:epoch", "executed a command");
        searchFor(document.querySelector(".modifier").textContent + "+K");
        await until(() => $("rows").textContent.includes("/tools"), "keyboard shortcut");
        searchFor("free memory");
        await until(() => $("rows").textContent.includes("/sleep"), "search keywords");
        expect(!$("rows").querySelector("a"), "action as navigation");
        searchFor("<img src=x>");
        await until(() => !$("empty").hidden, "empty state");
        expect(!document.querySelector("img") && !$("rows").children.length, "literal search");
        $("query").dispatchEvent(new KeyboardEvent("keydown",{key:"Escape",bubbles:true}));
        await until(() => !$("paging").hidden && $("query").value === "", "escape resets");
        expect($("before").disabled && !$("after").disabled, "first page");
        const first = $("rows").firstElementChild.textContent;
        $("after").click();
        expect(first !== $("rows").firstElementChild.textContent, "next page");
        $("before").click();
        expect(first === $("rows").firstElementChild.textContent, "previous page");
        document.querySelector('[data-section="Media"]').click();
        await until(() => $("topic").textContent === "Media", "media chapter");
        expect($("rows").textContent.includes("/subtitles") && !$("rows").textContent.includes("/reader"), "category filtering");
        scrollTo(0,0);
    )JS"sv);
    screenshot(*view, "guide-media.png"sv);
    run(*view, R"JS(
        $("start").click();
        await until(() => !$("walkthroughs").hidden, "back to lessons");
        expect($("query").value === "" && $("start").getAttribute("aria-pressed") === "true","selection");
        const palette = {dark:true};
        for (const key of ["bg","panel","field","fg","muted","soft","line","edge","hover","active","disabled","link","fill","warn","mark","accent","jade","iris","sea"]) {
            palette[key] = ({bg:"#151815",panel:"#202420",fg:"#f3f2ea",muted:"#b7bdb4",line:"#41483e",link:"#ffa378",active:"#453127"})[key] || "#343935";
        }
        document.dispatchEvent(new CustomEvent("WebUIMessage",{detail:{name:"epoch:appearance",data:palette}}));
        await until(() => document.documentElement.dataset.epochScheme === "dark", "live look");
    )JS"sv);
    screenshot(*view, "guide-dark.png"sv);

    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 380, 760 });
    load(*view, "about:epoch"sv);
    run(*view, R"JS(
        await until(() => !$("query").disabled, "small guide");
        expect(document.documentElement.scrollWidth <= innerWidth, "narrow overflow");
        expect($("groups").lastElementChild.getBoundingClientRect().bottom < innerHeight, "unreachable categories");
        expect($("query").scrollWidth <= $("query").clientWidth + 2, "placeholder clipped");
        const [modifier, key] = document.querySelectorAll(".chord kbd");
        expect(modifier.getBoundingClientRect().top === key.getBoundingClientRect().top, "split shortcut");
    )JS"sv);
    screenshot(*view, "guide-narrow.png"sv);
    run(*view, R"JS(
        $("query").value = "/recall";
        $("query").dispatchEvent(new Event("input"));
        await until(() => $("rows").textContent.includes("kelp"), "long example");
        expect(document.documentElement.scrollWidth <= innerWidth, "example overflow");
    )JS"sv);
    screenshot(*view, "guide-example.png"sv);
    load(*view, "about:blank"sv);
    view->reset_viewport_size({ 850, 740 });
    is_private = true;
    load(*view, "about:epoch"sv);
    run(*view, R"JS(
        await until(() => !$("query").disabled, "private guide");
        expect(!$("private").hidden && $("start").hidden && !$("walkthroughs").children.length, "private steps");
        const result = await epoch.invoke("bar:guide", {private:false,query:""});
        expect(result.private && result.total > 15 && result.rows.every(r => !["/do","/chat","/notes","/temporary","/lab","/watch"].includes(r.command)), "cannot unfilter private list");
        expect($("list").textContent.includes("private window"), "private guidance");
    )JS"sv);
}
