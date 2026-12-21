/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include "PageTest.h"
#include <AK/LexicalPath.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>

TEST_CASE(about_newtab_runs_the_road_page_script)
{
    Test::HeadlessTestEnvironment environment { "TestNewTabPage"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 820 });

    size_t loads_finished = 0;
    view->on_load_finish = [&](auto const&) { ++loads_finished; };
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 1; });

    Utf16String title;
    view->on_title_change = [&](Utf16String const& new_title) { title = new_title; };

    view->load_from_browser_ui(URL::Parser::basic_parse("about:newtab?design=road"sv).release_value());
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 2; });

    EXPECT_EQ(title, "New Tab"sv);

    constexpr auto expected_state = R"({"mode":"home","cars":["classic","coupe","ghost","retro","round"],"swatches":4,"focused":"BODY"})"sv;
    view->run_javascript(R"js(
        document.title = JSON.stringify({
            mode: typeof window.epochState === 'function' ? window.epochState().mode : null,
            cars: Object.keys(window.CARS || {}).sort(),
            swatches: document.querySelectorAll('#swatches button').length,
            focused: document.activeElement ? document.activeElement.tagName : null,
        });
    )js"_string);

    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, expected_state);
    view->on_title_change = {};
    Epoch::TestPage::run(*view, R"(
        const request = window.requestAnimationFrame.bind(window);
        let draws = 0;
        window.requestAnimationFrame = fn => request(time => { draws++; fn(time); });
        epochRun('/work');
        await until(() => epochState().mode === 'dash', 'dashboard transition');
        expect($("widgets").querySelector("a")?.href === "about:dashboard?id=work", "work dashboard link");
        expect($("widgets").querySelectorAll("a").length === 3 && !window.epoch, "home must use links only");
        await sleep(250);
        const parked = draws;
        await sleep(250);
        expect(draws === parked, 'parked dashboard still requests frames');
        epochRun('/home');
        await until(() => epochState().mode === 'home', 'dashboard return');
        expect(draws > parked && draws < 200, 'unbounded road drawing');
    )"sv);
}
