/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <Dot/Dot.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/URL.h>
#include <LibWebView/Application.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

static JsonObject read_settings_json(StringView path)
{
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto bytes = MUST(file->read_until_eof());
    auto parsed = MUST(JsonValue::from_string(bytes));
    VERIFY(parsed.is_object());
    return parsed.as_object();
}

static bool has_site_keyword(JsonObject const& settings, StringView keyword, Optional<StringView> expected_template = {})
{
    auto keywords = settings.get_array("site_keywords"sv);
    if (!keywords.has_value())
        return false;
    for (auto const& entry : keywords->values()) {
        if (!entry.is_object())
            continue;
        auto const& obj = entry.as_object();
        if (obj.get_string("keyword"sv) == keyword) {
            if (!expected_template.has_value())
                return true;
            return obj.get_string("template"sv) == *expected_template;
        }
    }
    return false;
}

TEST_CASE(about_dot_settings_manages_quiet_launch_bangs_and_site_keywords)
{
    Test::HeadlessTestEnvironment environment { "TestDotSettingsPage"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto settings_path = LexicalPath::join(WebView::Application::profile().paths().data, "dot-settings.json"sv).string();
    EXPECT(Dot::quiet_launch());
    EXPECT(!FileSystem::exists(settings_path));

    bool loaded = false;
    size_t set_count = 0;
    Optional<JsonValue> last_answer;
    WebView::WebUI::add_application_page("dot-settings"_string, "Dot"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 id, String name, JsonValue data) {
            auto answer = Dot::answer(name, data);
            if (auto* web_ui = WebView::ApplicationWebUI::find(id); web_ui && answer.has_value()) {
                last_answer = *answer;
                web_ui->send_to_page(name, answer.release_value());
            }
            if (name == "loadDotSettings"sv)
                loaded = true;
            else if (name == "setDotSettings"sv)
                ++set_count;
        },
        .on_close = {},
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 820 });

    size_t loads_finished = 0;
    view->on_load_finish = [&](auto const&) { ++loads_finished; };
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 1; });

    view->load_from_browser_ui(URL::URL::about("dot-settings"sv));
    Core::EventLoop::current().spin_until([&] { return loads_finished >= 2 && loaded; });

    // Wait until the page script applies loaded settings, renders site keywords, and paints.
    Utf16String ready_title;
    view->on_title_change = [&](Utf16String const& new_title) { ready_title = new_title; };
    view->run_javascript(R"(
        (function poll() {
            const home = document.querySelector('#home');
            const quiet = document.querySelector('#quiet-launch');
            const bangs = document.querySelector('#bangs');
            const rows = document.querySelectorAll('#site-keywords .keyword-row');
            if (home && !home.disabled && home.value === 'road' && home.options.length === 18 && quiet && !quiet.disabled && quiet.checked && bangs && !bangs.disabled && bangs.checked && rows.length === 8) {
                requestAnimationFrame(() => requestAnimationFrame(() => {
                    document.title = 'dot-settings-ready';
                }));
                return;
            }
            setTimeout(poll, 10);
        })();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return ready_title == "dot-settings-ready"sv; });

    if (auto screenshot_dest = Core::Environment::get("DOT_SETTINGS_SCREENSHOT_PATH"sv); screenshot_dest.has_value() && !screenshot_dest->is_empty()) {
        Optional<ErrorOr<LexicalPath>> screenshot_result;
        view->take_screenshot(WebView::ViewImplementation::ScreenshotType::Full)
            ->when_resolved([&](auto const& path) { screenshot_result = path; })
            .when_rejected([&](auto& error) { screenshot_result = move(error); });
        Core::EventLoop::current().spin_until([&] { return screenshot_result.has_value(); });
        auto captured = TRY_OR_FAIL(screenshot_result.release_value());
        auto png_file = TRY_OR_FAIL(Core::File::open(captured.string(), Core::File::OpenMode::Read));
        auto png_bytes = TRY_OR_FAIL(png_file->read_until_eof());
        auto out_file = TRY_OR_FAIL(Core::File::open(*screenshot_dest, Core::File::OpenMode::Write));
        TRY_OR_FAIL(out_file->write_until_depleted(png_bytes));
        (void)FileSystem::remove(captured.string(), FileSystem::RecursionMode::Disallowed);
    }

    // Flip "Quiet launch" from the page.
    size_t expected_sets = set_count + 1;
    view->run_javascript("document.querySelector('#quiet-launch').click();"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(!Dot::quiet_launch());
    EXPECT(FileSystem::exists(settings_path));
    EXPECT_EQ(read_settings_json(settings_path).get_bool("quiet_launch"sv), false);

    // Add a valid site keyword from the page and verify it is written to dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        document.querySelector('#keyword-input').value = 'docs';
        document.querySelector('#template-input').value = 'https://docs.test/search?q=%s';
        document.querySelector('#keyword-form').requestSubmit();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(!last_answer->as_object().has("error"sv));
    EXPECT(has_site_keyword(read_settings_json(settings_path), "docs"sv, "https://docs.test/search?q=%s"sv));

    // Reject an empty keyword in Rust without changing dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        document.querySelector('#keyword-input').value = '';
        document.querySelector('#template-input').value = 'https://empty.test/%s';
        document.querySelector('#keyword-form').requestSubmit();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(last_answer->as_object().get_string("error"sv).has_value());
    EXPECT(!has_site_keyword(read_settings_json(settings_path), ""sv));

    // Reject a URL without %s in Rust without changing dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        document.querySelector('#keyword-input').value = 'bad';
        document.querySelector('#template-input').value = 'https://bad.test/search';
        document.querySelector('#keyword-form').requestSubmit();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(last_answer->as_object().get_string("error"sv).has_value());
    EXPECT(!has_site_keyword(read_settings_json(settings_path), "bad"sv));

    // Flip "Bangs" switch off from the page.
    expected_sets = set_count + 1;
    view->run_javascript("document.querySelector('#bangs').click();"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT_EQ(read_settings_json(settings_path).get_bool("bangs"sv), false);

    // Choose a home design from the page and verify it is written to dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        const home = document.querySelector('#home');
        home.value = 'nebula';
        home.dispatchEvent(new Event('change'));
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(!last_answer->as_object().has("error"sv));
    EXPECT_EQ(read_settings_json(settings_path).get_string("home"sv), "nebula"sv);
    EXPECT_EQ(Dot::synced_new_tab_url("about:newtab"sv), "about:newtab?design=nebula"sv);
    EXPECT(!Dot::synced_new_tab_url("https://example.com/"sv).has_value());

    // Reject an unknown home design in Rust without changing dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        ladybird.sendMessage('setDotSettings', { home: 'not-a-design' });
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(last_answer->as_object().get_string("error"sv).has_value());
    EXPECT_EQ(read_settings_json(settings_path).get_string("home"sv), "nebula"sv);

    // Remove the "docs" site keyword from the page.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        const row = [...document.querySelectorAll('#site-keywords .keyword-row')]
            .find(r => r.querySelector('.keyword-badge')?.textContent === 'docs');
        row.querySelector('button').click();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(!has_site_keyword(read_settings_json(settings_path), "docs"sv));
}
