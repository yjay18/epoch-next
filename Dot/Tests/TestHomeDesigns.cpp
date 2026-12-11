/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include "PageTest.h"
#include <AK/LexicalPath.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <Dot/Dot.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebCommon/HTML/VisibilityState.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/ProcessSnapshot.h>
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

TEST_CASE(measure_nebula_at_rest)
{
    if (!Core::Environment::get("DOT_HOME_BENCH"sv).has_value())
        return;

    using namespace Dot::TestPage;
    Test::HeadlessTestEnvironment environment { "DotHomeBench"sv, 55 };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view();
    load(*view, "about:newtab?design=nebula"sv);

    // Count actual draws, not the callback rate of a display that might run at 120 Hz.
    run(*view, R"(
        window.draws = 0;
        const draw = WebGL2RenderingContext.prototype.drawArraysInstanced;
        WebGL2RenderingContext.prototype.drawArraysInstanced = function(...args) {
            window.draws++;
            return draw.apply(this, args);
        };
        await until(() => draws > 0 && !DotThemeHost.status().active, 'launch');
    )"sv);

    auto wait = [](int ms) {
        bool expired = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(ms), [&] { expired = true; });
        timer->start();
        Core::EventLoop::current().spin_until([&] { return expired; });
    };
    auto sample = [&](StringView phase) {
        run(*view, "window.draws = 0;"sv);
        (void)WebView::process_snapshots(WebView::Application::process_manager());
        wait(4000);
        auto snapshots = WebView::process_snapshots(WebView::Application::process_manager());
        Utf16String sample;
        view->on_title_change = [&](Utf16String const& title) { sample = title; };
        view->run_javascript("document.title = 'draws ' + window.draws + ' quality ' + DotThemeHost.status().quality;"_string);
        Core::EventLoop::current().spin_until([&] { return sample.utf16_view().starts_with("draws "sv); });
        view->on_title_change = {};
        bool found = false;
        for (auto const& process : snapshots) {
            if (process.pid != view->web_content_pid())
                continue;
            dbgln("Nebula {} 4s: {}, WebContent CPU {}%, footprint {} KiB", phase, sample, process.cpu_percent, process.memory_usage_bytes / KiB);
            found = true;
        }
        EXPECT(found);
        if (phase == "hidden"sv)
            run(*view, "expect(window.draws === 0 && !DotThemeHost.status().mounted, 'hidden renderer ran');"sv);
        else
            run(*view, "expect(window.draws > 0 && window.draws < 180, 'idle pacing ' + window.draws);"sv);
    };
    wait(4500);
    sample("idle 1"sv);
    sample("idle 2"sv);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
    wait(500);
    sample("hidden"sv);
    view->set_system_visibility_state(Web::HTML::VisibilityState::Visible);
    wait(2000);
    run(*view, "expect(!document.hidden && DotThemeHost.status().mounted && window.draws > 0, 'remount ' + window.draws);"sv);
    run(*view, R"(
        window.draws = 0;
        DotThemeHost.play('launch', {state:'blank'}, {state:'home'});
        await until(() => window.draws > 1 && !DotThemeHost.status().active, 'second launch');
        expect(window.draws < 140, 'unbounded animation work');
    )"sv);
    dbgln("Nebula resumed");
    load(*view, "about:blank"sv);
}
