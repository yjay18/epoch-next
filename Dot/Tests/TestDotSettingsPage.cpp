/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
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

TEST_CASE(about_dot_settings_flips_quiet_launch_and_writes_disk)
{
    Test::HeadlessTestEnvironment environment { "TestDotSettingsPage"sv };
    auto app = TRY_OR_FAIL(environment.create_application());

    auto settings_path = LexicalPath::join(WebView::Application::profile().paths().data, "dot-settings.json"sv).string();
    EXPECT(Dot::quiet_launch());
    EXPECT(!FileSystem::exists(settings_path));

    bool loaded = false;
    bool saved = false;
    WebView::WebUI::add_application_page("dot-settings"_string, "Dot"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = {},
        .on_message = [&](u64 id, String name, JsonValue data) {
            auto answer = Dot::answer(name, data);
            if (auto* web_ui = WebView::ApplicationWebUI::find(id); web_ui && answer.has_value())
                web_ui->send_to_page(name, answer.release_value());
            if (name == "loadDotSettings"sv)
                loaded = true;
            else if (name == "setDotSettings"sv)
                saved = true;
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

    // Wait until the page script applies the loaded setting, enables the switch, and paints.
    Utf16String ready_title;
    view->on_title_change = [&](Utf16String const& new_title) { ready_title = new_title; };
    view->run_javascript(R"(
        (function poll() {
            const input = document.querySelector('#quiet-launch');
            if (input && !input.disabled && input.checked) {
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
    view->run_javascript("document.querySelector('#quiet-launch').click();"_string);
    Core::EventLoop::current().spin_until([&] { return saved; });

    EXPECT(!Dot::quiet_launch());
    EXPECT(FileSystem::exists(settings_path));

    auto file = TRY_OR_FAIL(Core::File::open(settings_path, Core::File::OpenMode::Read));
    auto bytes = TRY_OR_FAIL(file->read_until_eof());
    auto parsed = TRY_OR_FAIL(JsonValue::from_string(bytes));
    EXPECT(parsed.is_object());
    EXPECT_EQ(parsed.as_object().get_bool("quiet_launch"sv), false);
}
