/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include "../../Tests/LibWebView/HeadlessTest.h"
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <Epoch/Epoch.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

namespace Epoch::TestPage {

inline NonnullOwnPtr<WebView::HeadlessWebView> make_view(int width = 1280, int height = 820)
{
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = MUST(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { width, height });
    view->on_web_content_crashed = [](auto) { warnln("Epoch Next test page crashed"); _Exit(EXIT_FAILURE); };
    bool loaded = false;
    view->on_load_finish = [&](auto const&) { loaded = true; };
    Core::EventLoop::current().spin_until([&] { return loaded; });
    view->on_load_finish = {};
    return view;
}

inline void load(WebView::HeadlessWebView& view, StringView address)
{
    auto url = URL::Parser::basic_parse(address).value();
    bool loaded = false;
    view.on_load_finish = [&](auto const& loaded_url) { loaded = loaded_url == url; };
    view.load_from_browser_ui(url);
    Core::EventLoop::current().spin_until([&] { return loaded; });
    view.on_load_finish = {};
}

inline void run(WebView::HeadlessWebView& view, StringView script)
{
    static int sequence = 0;
    auto expected = MUST(String::formatted("check passed {}", ++sequence));
    dbgln("Running WebUI check {}", sequence);
    Utf16String title;
    // A native event loop iteration can deliver multiple title changes. Keep
    // the first test outcome even if an asynchronous page update follows it.
    view.on_title_change = [&](Utf16String const& value) {
        if (value == expected.bytes_as_string_view() || value.utf16_view().starts_with("check failed"sv))
            title = value;
    };
    view.run_javascript(MUST(String::formatted(R"JS(
        (async () => {{
            document.title = "checking";
            const $ = id => document.getElementById(id);
            const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));
            const expect = (test, label) => {{ if (!test) throw new Error(label); }};
            async function until(fn, label) {{
                for (let i = 0; i < 300; i++) {{
                    if (fn()) return;
                    await sleep(20);
                }}
                throw new Error(label);
            }}
            try {{
                {}
                document.title = "{}";
            }} catch (e) {{
                document.title = "check failed " + e.message;
            }}
        }})();
    )JS", script, expected)));
    Core::EventLoop::current().spin_until([&] { return title == expected.bytes_as_string_view() || title.utf16_view().starts_with("check failed"sv); });
    view.on_title_change = {};
    EXPECT_EQ(title, expected.bytes_as_string_view());
}

inline void screenshot(WebView::HeadlessWebView& view, StringView filename)
{
    auto directory = Core::Environment::get("EPOCH_SCREENSHOT_DIR"sv);
    if (!directory.has_value())
        return;
    run(view, "await document.fonts.ready; await sleep(250);"sv);
    Optional<ErrorOr<LexicalPath>> screenshot;
    // Ask WebContent to repaint. The shared display buffer can retain its original size
    // when the viewport shrinks, with stale pixels outside the new viewport.
    view.take_screenshot(WebView::ViewImplementation::ScreenshotType::Full)
        ->when_resolved([&](auto const& path) { screenshot = path; })
        .when_rejected([&](auto& error) { screenshot = move(error); });
    Core::EventLoop::current().spin_until([&] { return screenshot.has_value(); });
    auto path = MUST(screenshot.release_value());
    auto source = MUST(Core::File::open(path.string(), Core::File::OpenMode::Read));
    auto output = MUST(Core::File::open(LexicalPath::join(*directory, filename).string(), Core::File::OpenMode::Write));
    MUST(output->write_until_depleted(MUST(source->read_until_eof())));
    (void)FileSystem::remove(path.string(), FileSystem::RecursionMode::Disallowed);
}

}
