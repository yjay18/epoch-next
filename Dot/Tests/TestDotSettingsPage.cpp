/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include "HeadlessTest.h"
#include "PageTest.h"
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
            if (tools && home && !home.disabled && home.value === 'nebula' && home.options.length === 19 && quiet && !quiet.disabled && quiet.checked && bangs && !bangs.disabled && bangs.checked && rows.length === 8) {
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

    auto before_gallery = set_count;
    Dot::TestPage::run(*view, R"JS(
        expect(!$("designs").open && !$("gallery-grid").childElementCount, "lazy previews");
        $("browse-designs").click();
        const grid = $("gallery-grid");
        const choice = id => grid.querySelector('[data-scene="' + id + '"]');
        expect($("designs").open && grid.children.length === 19, "full design collection");
        expect(choice("road").getAttribute("aria-pressed") === "true", "saved choice");
        await until(() => [...grid.querySelectorAll("img")].every(i => i.complete && i.naturalWidth === 416), "previews");
        expect(!document.querySelector("canvas, iframe") && !grid.querySelector("a"), "static selection only");
        expect(grid.scrollWidth <= grid.clientWidth + 1, "grid fits");
        window.checkGalleryLayout = () => {
            const box = $("designs").getBoundingClientRect();
            expect(Math.abs(box.x + box.width / 2 - innerWidth / 2) <= 10, "centered dialog");
            let bottom = 0, lastTop = 0;
            for (const tile of grid.children) {
                const bounds = tile.getBoundingClientRect();
                if (bounds.top !== lastTop) {
                    expect(bounds.top >= bottom && bounds.height > 100, "distinct rows");
                    lastTop = bounds.top;
                    bottom = bounds.bottom;
                }
                const label = tile.lastElementChild.getBoundingClientRect();
                expect(label.bottom <= bounds.bottom + 1 && label.top >= tile.firstElementChild.getBoundingClientRect().bottom - 1, "label fits");
            }
        };
        checkGalleryLayout();
        choice("road").dispatchEvent(new KeyboardEvent("keydown", {key:"ArrowRight",bubbles:true}));
        expect(document.activeElement === choice("kinetic") && !$("gallery-kinetic").hidden, "keyboard selection");
        $("gallery-shape").value = "4";
        $("gallery-shape").dispatchEvent(new Event("change"));
        expect(choice("kinetic").querySelector("img").src.endsWith("kinetic-4.png"), "Globe thumbnail");
        $("gallery-still").click();
        expect($("home").value === "road" && !$("home-still").checked, "edits deferred");
    )JS"sv);
    Dot::TestPage::screenshot(*view, "home-gallery.png"sv);
    view->reset_viewport_size({ 1152, 688 });
    Dot::TestPage::run(*view, R"JS(
        await until(() => innerHeight === 688, "laptop gallery");
        checkGalleryLayout();
        const grid = $("gallery-grid");
        expect(grid.scrollHeight <= grid.clientHeight + 1, "all designs on a short laptop");
        const shuffle = grid.querySelector('[data-scene="shuffle"]');
        shuffle.click();
        shuffle.dispatchEvent(new KeyboardEvent("keydown", {key:"ArrowDown",bubbles:true}));
        expect(document.activeElement.offsetTop > shuffle.offsetTop, "keyboard leaves the double-width tile");
        grid.querySelector('[data-scene="kinetic"]').click();
    )JS"sv);
    view->reset_viewport_size({ 380, 748 });
    Dot::TestPage::run(*view, R"JS(
        await until(() => innerWidth === 380, "narrow gallery");
        await sleep(100);
        const grid = $("gallery-grid");
        expect(grid.scrollWidth <= grid.clientWidth + 1 && grid.scrollHeight > grid.clientHeight, "scrolling fits");
        checkGalleryLayout();
        expect($("gallery-apply").getBoundingClientRect().right <= innerWidth &&
            $("gallery-shape").getBoundingClientRect().bottom < innerHeight, "reachable controls");
    )JS"sv);
    Dot::TestPage::screenshot(*view, "home-narrow.png"sv);
    Dot::TestPage::run(*view, R"JS(
        $("gallery-cancel").click();
        await until(() => !$("gallery-grid").childElementCount, "release previews");
        expect($("home").value === "road" && !$("home-still").checked, "cancel");
    )JS"sv);
    EXPECT_EQ(set_count, before_gallery);
    view->reset_viewport_size({ 1280, 820 });
    Dot::TestPage::run(*view, R"JS(
        window.pickHome = (key, value) => {
            $(key).value = value;
            $(key).dispatchEvent(new Event('change'));
        };
        location.hash = "#home";
        await until(() => $("designs").open, "open from /start");
        expect(!$("gallery-still").checked, "start from saved preferences");
        document.querySelector('[data-scene="shuffle"]').click();
        $("gallery-apply").click();
        await until(() => !$("shuffle-note").hidden && $("shape-row").hidden, "shuffle description");
        await until(() => !location.hash && !$("gallery-grid").childElementCount, "closed and cleaned up");
        pickHome("home", "kinetic");
        await until(() => !$("shape-row").hidden && !$("home-shape").disabled && $("shuffle-note").hidden, "kinetic choices");
        pickHome("home-shape", "4");
        expect((await dot.invoke("loadDotSettings")).home_shape === 4, "globe");
        $("home-still").click();
        const stored = await dot.invoke("loadDotSettings");
        expect(stored.home === "kinetic" && stored.home_shape === 4 && stored.home_still, "stored kinetic preferences");
    )JS"sv);
    EXPECT_EQ(Dot::synced_new_tab_url("about:newtab"sv), "about:newtab?design=kinetic&shape=4&motion=still"sv);
    Dot::TestPage::run(*view, R"JS(
        $("home-still").click();
        await dot.invoke("loadDotSettings");
        pickHome("home", "road");
        await until(() => $("shape-row").hidden && !$("home-still").checked, "road restored");
    )JS"sv);
    // Remove the "docs" site keyword from the page.
    expected_sets = set_count + 1;
    view->on_title_change = [&](Utf16String const& new_title) { ready_title = new_title; };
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
    auto session = TRY_OR_FAIL(Core::File::open(MUST(String::formatted("{}/session.json", source)), Core::File::OpenMode::Write));
    TRY_OR_FAIL(session->write_until_depleted(R"JSON({"v":2,"current":"study","spaces":{"study":{
        "tabs":[{"url":"https://harbour.test/left","group":0},{"url":"https://harbour.test/pier","pinned":true},{"url":"https://harbour.test/right","group":0,"active":true}],
        "groups":[{"name":"Harbour","color":"#5aa9e6","collapsed":true}],"splits":[{"a":2,"b":0,"ratio":0.39}]}}})JSON"sv.bytes()));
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

    auto imported_spaces = LexicalPath::join(WebView::Application::profile().paths().data, "spaces.json"sv).string();
    for (int pass : { 0, 1, 2 }) {
        title = {};
        view->run_javascript(R"(
            document.title = 'finding';
            document.querySelector('#import-find').click();
            (function poll() {
                const status = document.querySelector('#import-status').textContent;
                const button = document.querySelector('#import-start');
                if (!button.disabled || !document.querySelector('#import-find').disabled)
                    document.title = document.querySelector('#import-layout').hidden || document.querySelector('#import-spaces').checked
                        || document.querySelector('#import-tab-count').textContent !== 'Save 3 open web tabs as 1 Space'
                        ? 'Wrong Space preview' : status;
                else
                    setTimeout(poll, 15);
            })();
        )"_string);
        Core::EventLoop::current().spin_until([&] { return title != ""sv && title != "finding"sv; });
        EXPECT_EQ(title, "Main has 1 note to import."sv);
        EXPECT_EQ(FileSystem::exists(imported_note), pass != 0);
        EXPECT_EQ(FileSystem::exists(imported_spaces), pass == 2);
        if (pass > 0) {
            view->run_javascript("document.querySelector('#import-spaces').click(); document.querySelector('#import-spaces').scrollIntoView({block:'center'}); document.title = 'chosen'"_string);
            Core::EventLoop::current().spin_until([&] { return title == "chosen"sv; });
            if (pass == 1) {
                // The screenshot helper uses its own title-based readiness
                // check. Restore the import progress listener for the next pass.
                auto progress = move(view->on_title_change);
                Dot::TestPage::screenshot(*view, "import-layout.png"sv);
                view->on_title_change = move(progress);
            }
        }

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
        EXPECT_EQ(title, pass == 0
                ? "Imported 1 note."sv
                : pass == 1 ? "Imported 1 Space. Saved 3 tabs without opening any pages."sv
                            : "Nothing new to import. Kept 1 existing Space."sv);
        EXPECT(FileSystem::exists(imported_note));
        EXPECT_EQ(FileSystem::exists(imported_spaces), pass > 0);
        if (pass > 0) {
            auto saved = Dot::answer("spaces:list"sv, JsonObject {});
            VERIFY(saved.has_value() && saved->is_object());
            EXPECT_EQ(saved->as_object().get_integer<int>("total"sv), 1);
        }
    }
}
