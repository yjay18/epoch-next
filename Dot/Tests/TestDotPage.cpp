/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include <AK/LexicalPath.h>
#include <AK/Utf16String.h>
#include <Dot/Dot.h>
#include <LibCore/EventLoop.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/URL.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

// The browser's UI answers about:dot with Dot::answer(). A windowless test has no UI, so it answers the page the same way.
TEST_CASE(about_dot_shows_the_answer_of_dots_rust_core)
{
    Test::HeadlessTestEnvironment environment { "TestDotPage"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto expected_value = Dot::answer("hello"sv);
    if (!expected_value.has_value() || !expected_value->is_string()) {
        FAIL("Dot's core has no string answer to hello");
        return;
    }
    auto expected = expected_value->as_string();

    WebView::WebUI::add_application_page("dot"_string, "Dot"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [](u64 id, String name, JsonValue data) {
            auto answer = Dot::answer(name, data);
            if (auto* web_ui = WebView::ApplicationWebUI::find(id); web_ui && answer.has_value())
                web_ui->send_to_page(name, answer.release_value());
        },
        .on_close = {},
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });

    size_t loads_finished = 0;
    view->on_load_finish = [&](auto const&) { ++loads_finished; };
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 1; });

    Utf16String title;
    view->on_title_change = [&](Utf16String const& new_title) { title = new_title; };
    view->load_from_browser_ui(URL::URL::about("dot"sv));
    Core::EventLoop::current().spin_until([&] { return title == expected.bytes_as_string_view(); });

    Optional<size_t> matches;
    view->on_find_in_page = [&](size_t, Optional<size_t> const& total) { matches = total.value_or(0); };
    view->find_in_page(Utf16String::from_utf8(expected));
    Core::EventLoop::current().spin_until([&] { return matches.has_value(); });
    EXPECT_EQ(matches.value(), 1u);
}
