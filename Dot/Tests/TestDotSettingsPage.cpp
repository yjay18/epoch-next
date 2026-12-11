/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include <AK/Array.h>
#include <AK/ScopeGuard.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <Dot/Dot.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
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
    for (auto key : { "XDG_DATA_HOME"sv, "XDG_CACHE_HOME"sv, "XDG_RUNTIME_DIR"sv })
        TRY_OR_FAIL(Core::Environment::set(key, environment.directory(), Core::Environment::Overwrite::Yes));
    auto app = TRY_OR_FAIL(environment.create_application(Array { "--temporary-profile"sv }));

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
            if (!data.is_object())
                return;
            auto method = data.as_object().get_string("method"sv);
            Dot::dispatch_page_message(name, data, [&](String const& reply_name, JsonValue const& reply) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(reply_name, reply);
                // A rejected setting replies ok:false with "error" and no result.
                if (auto result = reply.as_object().get("result"sv); result.has_value()) {
                    last_answer = *result;
                } else {
                    JsonObject failure;
                    failure.set("error"sv, reply.as_object().get_string("error"sv).value_or("Unknown error"_string));
                    last_answer = JsonValue { move(failure) };
                }
                if (method == "loadDotSettings"sv)
                    loaded = true;
                else if (method == "setDotSettings"sv)
                    ++set_count;
            });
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
            const tools = document.querySelector('.tool-links a[href="about:chat?view=models"]');
            if (tools && home && !home.disabled && home.value === 'nebula' && home.options.length === 18 && quiet && !quiet.disabled && quiet.checked && bangs && !bangs.disabled && bangs.checked && rows.length === 8) {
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

    // The page shows the rejection under the keyword form.
    ready_title = {};
    view->run_javascript(R"(
        document.title = 'keyword-error-check';
        (function poll() {
            if (document.querySelector('#keyword-status').textContent === 'Use a unique keyword')
                document.title = 'keyword-error-shown';
            else
                setTimeout(poll, 10);
        })();
    )"_string);
    Core::EventLoop::current().spin_until([&] { return ready_title == "keyword-error-shown"sv; });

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
        home.value = 'road';
        home.dispatchEvent(new Event('change'));
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(!last_answer->as_object().has("error"sv));
    EXPECT_EQ(read_settings_json(settings_path).get_string("home"sv), "road"sv);
    EXPECT_EQ(Dot::synced_new_tab_url("about:newtab"sv), "about:newtab?design=road"sv);
    EXPECT(!Dot::synced_new_tab_url("https://example.com/"sv).has_value());

    // Reject an unknown home design in Rust without changing dot-settings.json.
    expected_sets = set_count + 1;
    view->run_javascript(R"(
        dot.invoke('setDotSettings', { home: 'not-a-design' }).catch(() => {});
    )"_string);
    Core::EventLoop::current().spin_until([&] { return set_count >= expected_sets; });
    EXPECT(last_answer.has_value() && last_answer->is_object());
    EXPECT(last_answer->as_object().get_string("error"sv).has_value());
    EXPECT_EQ(read_settings_json(settings_path).get_string("home"sv), "road"sv);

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

TEST_CASE(about_dot_settings_previews_and_repeats_electron_import)
{
    Test::HeadlessTestEnvironment environment { "TestDotImportPage"sv };
    for (auto key : { "XDG_DATA_HOME"sv, "XDG_CACHE_HOME"sv, "XDG_RUNTIME_DIR"sv })
        TRY_OR_FAIL(Core::Environment::set(key, environment.directory(), Core::Environment::Overwrite::Yes));
    auto app = TRY_OR_FAIL(environment.create_application(Array { "--temporary-profile"sv }));
    auto source = MUST(String::formatted("{}/electron-fixture", environment.directory()));
    auto docs = MUST(String::formatted("{}/docs", source));
    TRY_OR_FAIL(Core::System::mkdir(source, 0700));
    TRY_OR_FAIL(Core::System::mkdir(docs, 0700));
    ScopeGuard restore_override = [previous = Core::Environment::get("DOT_IMPORT_FROM"sv)] {
        if (previous.has_value())
            MUST(Core::Environment::set("DOT_IMPORT_FROM"sv, *previous, Core::Environment::Overwrite::Yes));
        else
            MUST(Core::Environment::unset("DOT_IMPORT_FROM"sv));
    };
    TRY_OR_FAIL(Core::Environment::set("DOT_IMPORT_FROM"sv, source, Core::Environment::Overwrite::Yes));
    auto note = MUST(String::formatted("{}/aaaaaaaaaaaaaaaa.json", docs));
    auto fixture = TRY_OR_FAIL(Core::File::open(note, Core::File::OpenMode::Write));
    TRY_OR_FAIL(fixture->write_until_depleted(R"({"id":"aaaaaaaaaaaaaaaa","createdAt":0,"updatedAt":1,"title":"Fixture","markdown":"Hello","by":"owner","revisions":[]})"sv.bytes()));

    WebView::WebUI::add_application_page("dot-settings"_string, "Dot"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [](u64 id, String name, JsonValue data) {
            Dot::dispatch_page_message(name, data, [id](String const& reply_name, JsonValue const& reply) {
                if (auto* web_ui = WebView::ApplicationWebUI::find(id))
                    web_ui->send_to_page(reply_name, reply);
            });
        },
        .on_close = {},
    });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 820 });
    size_t loaded = 0;
    view->on_load_finish = [&](auto const&) { ++loaded; };
    Core::EventLoop::current().spin_until([&] { return loaded == 1; });
    view->load_from_browser_ui(URL::URL::about("dot-settings"sv));
    Core::EventLoop::current().spin_until([&] { return loaded >= 2; });
    Utf16String title;
    view->on_title_change = [&](Utf16String const& new_title) { title = new_title; };
    auto imported_note = LexicalPath::join(WebView::Application::profile().paths().data, "docs/aaaaaaaaaaaaaaaa.json"sv).string();

    for (auto expected : { 1, 0 }) {
        title = {};
        view->run_javascript(R"(
            document.title = 'finding';
            document.querySelector('#import-find').click();
            (function poll() {
                const status = document.querySelector('#import-status').textContent;
                const button = document.querySelector('#import-start');
                if (!button.disabled || !document.querySelector('#import-find').disabled)
                    document.title = status;
                else
                    setTimeout(poll, 15);
            })();
        )"_string);
        Core::EventLoop::current().spin_until([&] { return title != ""sv && title != "finding"sv; });
        EXPECT_EQ(title, "Main has 1 note to import."sv);
        EXPECT_EQ(FileSystem::exists(imported_note), expected == 0);

        title = {};
        view->run_javascript(R"(
            document.title = 'importing';
            document.querySelector('#import-start').click();
            (function poll() {
                if (!document.querySelector('#import-find').disabled)
                    document.title = document.querySelector('#import-status').textContent;
                else
                    setTimeout(poll, 15);
            })();
        )"_string);
        Core::EventLoop::current().spin_until([&] { return title != ""sv && title != "importing"sv; });
        EXPECT_EQ(title, expected == 1
                ? "Imported 1 note."sv
                : "Nothing new to import."sv);
        EXPECT(FileSystem::exists(imported_note));
    }
}
