/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include "PageTest.h"
#include <AK/JsonArray.h>
#include <AK/LexicalPath.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <Epoch/Epoch.h>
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
            mounted: Boolean(window.EpochThemeHost && window.EpochThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.epochState !== 'undefined',
            hasSwatches: document.querySelector('#swatches') !== null,
            hasField: typeof window.EpochThemeField !== 'undefined',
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
            mounted: Boolean(window.EpochThemeHost && window.EpochThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.epochState !== 'undefined',
            hasField: typeof window.EpochThemeField === 'function',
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
            mounted: Boolean(window.EpochThemeHost && window.EpochThemeHost.status().mounted),
            hasRoadCars: typeof window.CARS !== 'undefined',
            hasRoadState: typeof window.epochState !== 'undefined',
            hasSwatches: document.querySelector('#swatches') !== null,
            hasField: typeof window.EpochThemeField !== 'undefined',
            focused: document.activeElement ? document.activeElement.tagName : null,
        });
    )js"_string);
    Core::EventLoop::current().spin_until([&] { return title != "New Tab"sv; });
    EXPECT_EQ(title, expected_nebula);
}

TEST_CASE(home_url_classification)
{
    EXPECT(Epoch::is_home_url("about:newtab"sv));
    EXPECT(Epoch::is_home_url("about:newtab?design=nebula"sv));
    EXPECT(Epoch::is_home_url("about:newtab?design=lunar"sv));
    EXPECT(Epoch::is_home_url("about:newtab?design=road"sv));
    EXPECT(Epoch::is_home_url("about:newtab?design=kinetic&shape=5&motion=still"sv));
    EXPECT(Epoch::is_home_url("about:newtab?design=shuffle"sv));
    EXPECT(!Epoch::is_home_url("about:newtab?design=kinetic&shape=6"sv));
    EXPECT(!Epoch::is_home_url("about:newtab?design=kinetic&shape=1&extra=1"sv));
    EXPECT(!Epoch::is_home_url("about:newtab?design=field"sv));
    EXPECT(!Epoch::is_home_url("about:newtab?design=bogus"sv));
    EXPECT(!Epoch::is_home_url("about:blank"sv));
    EXPECT(!Epoch::is_home_url("https://example.com/"sv));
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
                mounted: Boolean(window.EpochThemeHost && window.EpochThemeHost.status().mounted),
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
                    mounted: Boolean(window.EpochThemeHost && window.EpochThemeHost.status().mounted),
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
    if (!Core::Environment::get("EPOCH_HOME_BENCH"sv).has_value())
        return;

    using namespace Epoch::TestPage;
    Test::HeadlessTestEnvironment environment { "EpochHomeBench"sv, 55 };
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
        await until(() => draws > 0 && !EpochThemeHost.status().active, 'launch');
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
        view->run_javascript("document.title = 'draws ' + window.draws + ' quality ' + EpochThemeHost.status().quality;"_string);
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
            run(*view, "expect(window.draws === 0 && !EpochThemeHost.status().mounted, 'hidden renderer ran');"sv);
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
    run(*view, "expect(!document.hidden && EpochThemeHost.status().mounted && window.draws > 0, 'remount ' + window.draws);"sv);
    run(*view, R"(
        window.draws = 0;
        EpochThemeHost.play('launch', {state:'blank'}, {state:'home'});
        await until(() => window.draws > 1 && !EpochThemeHost.status().active, 'second launch');
        expect(window.draws < 140, 'unbounded animation work');
    )"sv);
    dbgln("Nebula resumed");
    load(*view, "about:blank"sv);
}

TEST_CASE(still_mode_keeps_the_clock_and_paints_only_on_demand)
{
    using namespace Epoch::TestPage;
    Test::HeadlessTestEnvironment environment { "EpochHomeStill"sv, 65 };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view();
    load(*view, "about:newtab?design=kinetic&shape=4&motion=still"sv);
    run(*view, R"(
        await until(() => window.EpochThemeHost?.status().mounted, "kinetic");
        const state = EpochThemeHost.status();
        expect(state.design === "kinetic" && state.shape === 4 && state.reduced && !state.active, "globe");
        const clock = document.querySelector("[data-dotted-clock]");
        expect(clock.textContent.includes(":"), "clock");
        expect(typeof window.epoch === "undefined", "no page bridge");
        window.draws = 0;
        const draw = WebGL2RenderingContext.prototype.drawArraysInstanced;
        WebGL2RenderingContext.prototype.drawArraysInstanced = function(...args) {
            window.draws++;
            return draw.apply(this, args);
        };
        dispatchEvent(new Event("resize"));
        await until(() => window.draws > 0, "redraw");
        await sleep(150);
        window.draws = 0;
        window.minute = clock.textContent;
        dispatchEvent(new MouseEvent("pointermove", { clientX: 410, clientY: 117 }));
        await sleep(400);
        expect(draws === 0 || minute !== clock.textContent, "pointer reactivated motion");
    )"sv);
    if (Core::Environment::get("EPOCH_HOME_BENCH"sv).has_value()) {
        load(*view, "about:newtab?design=nebula&motion=still"sv);
        run(*view, R"(
            await until(() => window.EpochThemeHost?.status().mounted, "steady Nebula");
            const draw = WebGL2RenderingContext.prototype.drawArraysInstanced;
            WebGL2RenderingContext.prototype.drawArraysInstanced = function(...args) {
                window.draws++;
                return draw.apply(this, args);
            };
            await sleep(300);
            window.draws = 0;
            window.minute = document.querySelector("[data-dotted-clock]").textContent;
        )"sv);
        (void)WebView::process_snapshots(WebView::Application::process_manager());
        bool done = false;
        auto timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(4), [&] { done = true; });
        timer->start();
        Core::EventLoop::current().spin_until([&] { return done; });
        auto snapshots = WebView::process_snapshots(WebView::Application::process_manager());
        Utf16String sample;
        view->on_title_change = [&](Utf16String const& title) { sample = title; };
        view->run_javascript("document.title = 'draws ' + window.draws + ' clock ' + window.minute + ' to ' + document.querySelector('[data-dotted-clock]').textContent;"_string);
        Core::EventLoop::current().spin_until([&] { return sample.utf16_view().starts_with("draws "sv); });
        view->on_title_change = {};
        for (auto const& process : snapshots) {
            if (process.pid == view->web_content_pid())
                dbgln("Nebula still 4s: {}, WebContent CPU {}%, footprint {} KiB", sample, process.cpu_percent, process.memory_usage_bytes / KiB);
        }
        run(*view, "expect(draws === 0 || (draws <= 1 && minute !== document.querySelector('[data-dotted-clock]').textContent), 'draws while still ' + draws);"sv);
    }
    load(*view, "about:newtab?design=road&motion=still"sv);
    run(*view, R"(
        await until(() => window.epochState?.().mode === "home", "still Road");
        expect(document.getElementById("motionNote").textContent.includes("still"), "road stays still");
        const original = window.requestAnimationFrame;
        window.framesRequested = 0;
        window.requestAnimationFrame = fn => { window.framesRequested++; return original.call(window,fn); };
        await sleep(400);
        expect(framesRequested <= 1, "idle Road " + framesRequested);
        epochRun("/weather rain");
        await until(() => framesRequested > 0, "redraw Road");
    )"sv);
}

// Rebuild the chooser illustrations from the actual scenes without
// launching a visible app or opening many concurrent WebGL contexts.
TEST_CASE(render_home_previews)
{
    if (!Core::Environment::get("EPOCH_HOME_PREVIEWS"sv).has_value())
        return;
    using namespace Epoch::TestPage;
    Test::HeadlessTestEnvironment environment { "EpochHomePreviews"sv, 110 };
    auto app = TRY_OR_FAIL(environment.create_application());
    auto view = make_view(416, 234);
    auto options = Epoch::answer("loadEpochSettings"sv);
    VERIFY(options.has_value() && options->is_object());
    auto rows = options->as_object().get_array("home_options"sv);
    VERIFY(rows.has_value());
    for (auto const& row : rows->values()) {
        auto id = row.as_object().get_string("id"sv).value();
        if (id == "shuffle"sv)
            continue;
        int last = id == "kinetic"sv ? 5 : 1;
        for (int shape = 1; shape <= last; ++shape) {
            auto suffix = last > 1 ? MUST(String::formatted("&shape={}", shape)) : String {};
            load(*view, MUST(String::formatted("about:newtab?design={}{}&motion=still", id, suffix)));
            dbgln("Home preview {} {}", id, shape);
            if (id == "road"sv) {
                run(*view, R"(
                    await until(() => window.epochState?.().mode === "home", "Road");
                    epochRun("/time dusk");
                    const style = document.createElement("style");
                    style.textContent = "body > :not(canvas) {display:none!important}";
                    document.head.append(style);
                )"sv);
            } else {
                run(*view, R"(
                    await until(() => window.EpochThemeHost?.status().mounted, "mounted");
                    const state = EpochThemeHost.status();
                    const query = new URLSearchParams(location.search);
                    expect(state.design === query.get("design") && state.shape === Number(query.get("shape") || 1), "scene settings");
                    expect(state.reduced && !state.active && document.querySelectorAll("canvas").length === 1, "one still canvas");
                    Date.prototype.toLocaleTimeString = () => "09:41";
                    Date.prototype.toLocaleDateString = () => "Mon 20 Apr";
                    EpochThemeHost.configure({look:"dark"});
                    const style = document.createElement("style");
                    style.textContent = ".dotted-home {display:none!important}";
                    document.head.append(style);
                )"sv);
            }
            auto filename = last > 1 ? MUST(String::formatted("kinetic-{}.png", shape)) : MUST(String::formatted("{}.png", id));
            screenshot(*view, filename);
        }
    }
}
