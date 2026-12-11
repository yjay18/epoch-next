/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include <AK/LexicalPath.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <Dot/Dot.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/VisibilityState.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>

TEST_CASE(about_newtab_mounts_chosen_design_without_loading_road_code)
{
    Test::HeadlessTestEnvironment environment { "TestHomeDesigns"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 820 });

    size_t loads_finished = 0;
    view->on_load_finish = [&](auto const&) { ++loads_finished; };
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 1; });

    Utf16String title;
    view->on_title_change = [&](Utf16String const& new_title) { title = new_title; };

    // Default home (bare about:newtab): mounts nebula, does not load road or field.js, takes no focus.
    view->load_from_browser_ui(URL::URL::about("newtab"sv));
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 2; });
    EXPECT_EQ(title, "New Tab"sv);

    constexpr auto expected_nebula = R"({"scene":"design","design":"nebula","mounted":true,"hasRoadCars":false,"hasRoadState":false,"hasSwatches":false,"hasField":false,"focused":"BODY"})"sv;
    view->run_javascript(R"js(
        document.title = JSON.stringify({
            scene: document.documentElement.dataset.scene || null,
            design: document.documentElement.dataset.dottedDesign || null,
            mounted: Boolean(window.DotThemeHost && window.DotThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.dotState !== 'undefined',
            hasSwatches: document.querySelector('#swatches') !== null,
            hasField: typeof window.DotThemeField !== 'undefined',
            focused: document.activeElement ? document.activeElement.tagName : null,
        });
    )js"_string);
    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, expected_nebula);

    // Field-based WebGL2 design: mounts lunar and loads field.js, never loads road.
    title = {};
    view->load_from_browser_ui(URL::Parser::basic_parse("about:newtab?design=lunar"sv).release_value());
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 3; });
    EXPECT_EQ(title, "New Tab"sv);

    constexpr auto expected_lunar = R"({"scene":"design","design":"lunar","mounted":true,"hasRoadCars":false,"hasRoadState":false,"hasField":true,"focused":"BODY"})"sv;
    view->run_javascript(R"js(
        document.title = JSON.stringify({
            scene: document.documentElement.dataset.scene || null,
            design: document.documentElement.dataset.dottedDesign || null,
            mounted: Boolean(window.DotThemeHost && window.DotThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.dotState !== 'undefined',
            hasField: typeof window.DotThemeField === 'function',
            focused: document.activeElement ? document.activeElement.tagName : null,
        });
    )js"_string);
    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, expected_lunar);

    // Unknown design query falls back to Nebula without loading road code.
    title = {};
    view->load_from_browser_ui(URL::Parser::basic_parse("about:newtab?design=unknown"sv).release_value());
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 4; });
    EXPECT_EQ(title, "New Tab"sv);

    view->run_javascript(R"js(
        document.title = JSON.stringify({
            scene: document.documentElement.dataset.scene || null,
            design: document.documentElement.dataset.dottedDesign || null,
            mounted: Boolean(window.DotThemeHost && window.DotThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.dotState !== 'undefined',
            hasSwatches: document.querySelector('#swatches') !== null,
            hasField: typeof window.DotThemeField !== 'undefined',
            focused: document.activeElement ? document.activeElement.tagName : null,
        });
    )js"_string);
    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, expected_nebula);
}

TEST_CASE(home_url_classification)
{
    EXPECT(Dot::is_home_url("about:newtab"sv));
    EXPECT(Dot::is_home_url("about:newtab?design=nebula"sv));
    EXPECT(Dot::is_home_url("about:newtab?design=lunar"sv));
    EXPECT(Dot::is_home_url("about:newtab?design=road"sv));
    EXPECT(!Dot::is_home_url("about:newtab?design=field"sv));
    EXPECT(!Dot::is_home_url("about:newtab?design=bogus"sv));
    EXPECT(!Dot::is_home_url("about:blank"sv));
    EXPECT(!Dot::is_home_url("https://example.com/"sv));
}

TEST_CASE(hiding_a_design_releases_its_renderer)
{
    Test::HeadlessTestEnvironment environment { "TestHomeDesignsHidden"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 800 });

    size_t loads_finished = 0;
    view->on_load_finish = [&](auto const&) { ++loads_finished; };
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 1; });

    Utf16String title;
    view->on_title_change = [&](Utf16String const& new_title) { title = new_title; };

    view->load_from_browser_ui(URL::Parser::basic_parse("about:newtab?design=nebula"sv).release_value());
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 2; });

    // Register listener before changing visibility so we observe the async IPC visibilitychange.
    view->run_javascript(R"js(
        document.addEventListener('visibilitychange', () => {
            document.title = JSON.stringify({
                hidden: document.hidden,
                mounted: Boolean(window.DotThemeHost && window.DotThemeHost.status().mounted),
            });
        }, { once: true });
    )js"_string);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, R"({"hidden":true,"mounted":false})"sv);

    title = {};
    view->run_javascript(R"js(
        document.addEventListener('visibilitychange', () => {
            requestAnimationFrame(() => {
                document.title = JSON.stringify({
                    hidden: document.hidden,
                    mounted: Boolean(window.DotThemeHost && window.DotThemeHost.status().mounted),
                });
            });
        }, { once: true });
    )js"_string);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
    Core::EventLoop::current().spin_until([&] { return !title.is_empty(); });
    EXPECT_EQ(title, R"({"hidden":false,"mounted":true})"sv);
}
