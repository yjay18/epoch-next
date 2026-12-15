/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <AK/Utf16String.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibGfx/SystemTheme.h>
#include <Epoch/Epoch.h>
#include <Epoch/EpochPage.h>
#include <LibDatabase/Database.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/FaviconStore.h>
#include <LibWebView/HistoryStore.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebUI.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>
#include <UI/Qt/BookmarksPage.h>

#ifdef AK_OS_MACOS
#    include <unistd.h>
#endif

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>

static URL::URL parse_url(StringView url)
{
    return URL::Parser::basic_parse(url).release_value();
}

static Optional<String> bookmark_favicon(Ladybird::BookmarkStore const& bookmarks, URL::URL const& url)
{
    return bookmarks.find_bookmark_by_url(url).value().bookmark().favicon_hash;
}

TEST_CASE(editing_a_bookmark_replaces_the_favicon_for_a_new_page)
{
    auto favicons = WebView::FaviconStore::create();
    auto old_hash = favicons->add_favicon(MUST(ByteBuffer::copy("old site icon"sv.bytes()))).release_value();
    auto new_hash = favicons->add_favicon(MUST(ByteBuffer::copy("new page icon"sv.bytes()))).release_value();
    auto bookmarks = Ladybird::BookmarkStore::create({}, *favicons);

    auto old_page = parse_url("https://example.com/page"sv);
    auto old_page_fragment = parse_url("https://example.com/page#section"sv);
    auto old_icon_url = parse_url("https://example.com/favicon.ico"sv);
    auto new_page = parse_url("https://example.com/other"sv);
    auto uncached_page = parse_url("https://example.org/uncached"sv);

    bookmarks.add_bookmark(old_page, {}, {});
    bookmarks.update_favicon(old_page, old_hash, old_icon_url, {});
    auto id = bookmarks.find_bookmark_by_url(old_page).value().id;

    bookmarks.edit_bookmark(id, old_page_fragment, "Updated title"_string, {});
    EXPECT_EQ(bookmark_favicon(bookmarks, old_page_fragment), old_hash);
    EXPECT(bookmarks.find_item_by_id(id).value().bookmark().favicon_is_site_fallback);

    bookmarks.edit_bookmark(id, new_page, {}, new_hash);
    EXPECT_EQ(bookmark_favicon(bookmarks, new_page), new_hash);
    EXPECT(bookmarks.favicon_png(new_hash).has_value());
    EXPECT(!bookmarks.find_item_by_id(id).value().bookmark().favicon_is_site_fallback);

    bookmarks.edit_bookmark(id, uncached_page, {}, {});
    EXPECT(!bookmark_favicon(bookmarks, uncached_page).has_value());
}

TEST_CASE(bookmark_favicons_match_all_page_and_redirect_urls)
{
    auto favicons = WebView::FaviconStore::create();
    auto hash = favicons->add_favicon(MUST(ByteBuffer::copy("page icon"sv.bytes()))).release_value();
    auto bookmarks = Ladybird::BookmarkStore::create({}, *favicons);

    auto page = parse_url("https://www.example.com/page?q=1"sv);
    auto fragment = parse_url("https://www.example.com/page?q=1#section"sv);
    auto redirect = parse_url("http://example.com/start"sv);
    auto bookmark_with_credentials = parse_url("https://user:password@www.example.com/page?q=1"sv);
    auto other_query = parse_url("https://www.example.com/page?q=2"sv);
    auto other_path = parse_url("https://www.example.com/other"sv);

    for (auto const& url : { page, fragment, redirect, bookmark_with_credentials, other_query, other_path })
        bookmarks.add_bookmark(url, {}, {});
    auto folder = bookmarks.add_folder("Folder"_string);
    bookmarks.add_bookmark(page, {}, {}, folder);

    auto icon_url = parse_url("https://www.example.com/page-icon.png"sv);
    Array redirect_sources { redirect };
    bookmarks.update_favicon(page, hash, icon_url, redirect_sources);

    for (auto const& url : { page, fragment, redirect, bookmark_with_credentials })
        EXPECT_EQ(bookmark_favicon(bookmarks, url), hash);
    EXPECT_EQ(bookmarks.find_item_by_id(folder).value().folder().children[0].bookmark().favicon_hash, hash);
    EXPECT(!bookmark_favicon(bookmarks, other_query).has_value());
    EXPECT(!bookmark_favicon(bookmarks, other_path).has_value());
}

TEST_CASE(bookmark_root_favicons_are_refreshed_and_preserve_page_favicons)
{
    QTemporaryDir directory;
    VERIFY(directory.isValid());
    ByteString path = qPrintable(directory.filePath("Bookmarks.json"));
    auto favicons = WebView::FaviconStore::create();
    auto root_hash = favicons->add_favicon(MUST(ByteBuffer::copy("root icon"sv.bytes()))).release_value();
    auto new_root_hash = favicons->add_favicon(MUST(ByteBuffer::copy("new root icon"sv.bytes()))).release_value();
    auto page_hash = favicons->add_favicon(MUST(ByteBuffer::copy("page icon"sv.bytes()))).release_value();

    auto page = parse_url("https://www.example.com/page"sv);
    auto fallback_page = parse_url("http://example.com/fallback"sv);
    auto page_with_own_icon = parse_url("https://example.com/specific"sv);
    auto page_added_with_cached_root_icon = parse_url("https://example.com/added"sv);
    auto page_edited_with_cached_root_icon = parse_url("https://example.com/edited"sv);
    auto original_page_to_edit = parse_url("https://example.org/"sv);
    auto different_port = parse_url("https://example.com:8443/fallback"sv);
    auto different_host = parse_url("https://sub.example.com/fallback"sv);
    auto root_icon_url = parse_url("https://www.example.com/favicon.ico"sv);
    {
        auto bookmarks = Ladybird::BookmarkStore::create(path, *favicons);
        for (auto const& url : { fallback_page, different_port, different_host })
            bookmarks.add_bookmark(url, {}, {});
        bookmarks.add_bookmark(page_with_own_icon, {}, page_hash);

        auto parameterized_root_url = parse_url("https://www.example.com/favicon.ico?v=1"sv);
        bookmarks.update_favicon(page, root_hash, parameterized_root_url, {});
        EXPECT(!bookmark_favicon(bookmarks, fallback_page).has_value());

        bookmarks.update_favicon(page, root_hash, root_icon_url, {});
        EXPECT_EQ(bookmark_favicon(bookmarks, fallback_page), root_hash);

        bookmarks.add_bookmark(page_added_with_cached_root_icon, {}, root_hash, {}, true);
        bookmarks.add_bookmark(original_page_to_edit, {}, {});
        auto id = bookmarks.find_bookmark_by_url(original_page_to_edit)->id;
        bookmarks.edit_bookmark(id, page_edited_with_cached_root_icon, {}, root_hash, true);
    }

    auto bookmarks = Ladybird::BookmarkStore::create(path, *favicons);
    bookmarks.update_favicon(page, new_root_hash, root_icon_url, {});
    EXPECT_EQ(bookmark_favicon(bookmarks, fallback_page), new_root_hash);
    EXPECT_EQ(bookmark_favicon(bookmarks, page_added_with_cached_root_icon), new_root_hash);
    EXPECT_EQ(bookmark_favicon(bookmarks, page_edited_with_cached_root_icon), new_root_hash);
    EXPECT_EQ(bookmark_favicon(bookmarks, page_with_own_icon), page_hash);
    EXPECT(!bookmark_favicon(bookmarks, different_port).has_value());
    EXPECT(!bookmark_favicon(bookmarks, different_host).has_value());
}

TEST_CASE(electron_import_applies_native_rows_once)
{
    QTemporaryDir source;
    QTemporaryDir destination;
    VERIFY(source.isValid() && destination.isValid());
    auto previous = qgetenv("EPOCH_IMPORT_FROM");
    ScopeGuard restore = [&] {
        if (previous.isNull())
            qunsetenv("EPOCH_IMPORT_FROM");
        else
            qputenv("EPOCH_IMPORT_FROM", previous);
    };
    qputenv("EPOCH_IMPORT_FROM", source.path().toUtf8());
    auto destination_path = destination.path().toUtf8();
    Epoch::init({ destination_path.constData(), static_cast<size_t>(destination_path.size()) });
    bool scale = qEnvironmentVariableIsSet("EPOCH_IMPORT_SCALE_TEST");
    int history_count = scale ? 200000 : 2;
    int bookmark_count = scale ? 10000 : 513;
    auto fixture = [&](QString name, QByteArray key, int count) {
        QFile file(source.filePath(name));
        VERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"v\":1,\"" + key + "\":[");
        for (int i = 1; i <= count; ++i) {
            auto id = QByteArray::number(i);
            if (i > 1)
                file.write(",");
            file.write("{\"id\":" + id + ",\"url\":\"https://fixture.test/" + id + "\",\"title\":\"Fixture\",\"at\":123,\"last\":456,\"count\":7,\"folder\":\"Reading\",\"space\":\"Work\"}");
        }
        file.write("]}");
    };
    fixture("bookmarks.json", "items", bookmark_count);
    fixture("history.json", "entries", history_count);
    auto favicons = WebView::FaviconStore::create();
    auto bookmark_path = destination.filePath("bookmarks.json").toUtf8();
    auto bookmarks = Ladybird::BookmarkStore::create(bookmark_path.constData(), *favicons);
    auto database = TRY_OR_FAIL(Database::Database::create(destination_path.constData(), "History"sv));
    VERIFY(MUST(WebView::FaviconStore::migrate_schema(*database)) == Database::MigrationOutcome::Success);
    VERIFY(MUST(WebView::HistoryStore::migrate_schema(*database)) == Database::MigrationOutcome::Success);
    auto history = TRY_OR_FAIL(WebView::HistoryStore::create(*database));
    auto existing = parse_url("https://fixture.test/2"sv);
    history->record_visit(existing, "Original"_string, UnixDateTime::from_milliseconds_since_epoch(222));
    {
        Ladybird::EpochPage page(0, false, WebView::IsPrivate::No, true);
        auto previous_home = qgetenv("HOME");
        ScopeGuard restore_home = [&] {
            if (previous_home.isNull())
                qunsetenv("HOME");
            else
                qputenv("HOME", previous_home);
            qputenv("EPOCH_IMPORT_FROM", source.path().toUtf8());
        };
        qputenv("HOME", destination_path);
        qunsetenv("EPOCH_IMPORT_FROM");
        JsonObject spoofed;
        spoofed.set("temporary"sv, false);
        page.import_step("import:find"sv, move(spoofed), true, false, bookmarks, *history);
        QElapsedTimer timeout;
        timeout.start();
        for (;;) {
            auto result = page.import_step("import:status"sv, {}, true, false, bookmarks, *history);
            if (result.get_string("state"sv) != "working"sv) {
                EXPECT_EQ(result.get_string("message"sv), "Set EPOCH_IMPORT_FROM to use import in a temporary profile"sv);
                break;
            }
            VERIFY(timeout.elapsed() < 5000);
            QThread::msleep(1);
        }
    }
    for (int attempt = scale ? 1 : 0; attempt < 3; ++attempt) {
        Ladybird::EpochPage page(0, false, WebView::IsPrivate::No, true);
        bool first = attempt == 1;
        if (first) {
            auto reopened = Ladybird::BookmarkStore::create(bookmark_path.constData(), *favicons);
            EXPECT(reopened.root_items().is_empty());
        }
        QElapsedTimer total;
        total.start();
        qint64 longest = 0;
        qint64 longest_bookmarks = 0;
        int step_number = 0;
        int slowest_step = 0;
        auto step = [&](StringView method, bool activated = false) {
            JsonObject data;
            data.set("profile"sv, "legacy"_string);
            QElapsedTimer timer;
            timer.start();
            auto result = page.import_step(method, move(data), true, activated, bookmarks, *history);
            ++step_number;
            auto duration = timer.nsecsElapsed();
            if (result.has("lastBookmarks"sv))
                longest_bookmarks = qMax(longest_bookmarks, duration);
            if (duration > longest) {
                longest = duration;
                slowest_step = step_number;
            }
            return result;
        };
        auto poll = [&](StringView state) {
            for (;;) {
                auto result = step("import:status"sv);
                VERIFY(result.get_string("state"sv) != "error"sv && total.elapsed() < 300000);
                if (result.get_string("state"sv) == state)
                    return result;
                if (result.get_string("state"sv) == "working"sv)
                    QThread::msleep(1);
            }
        };
        step("import:find"sv);
        poll("ready"sv);
        Ladybird::EpochPage other_page(1, false, WebView::IsPrivate::No, true);
        EXPECT_EQ(other_page.import_step("import:status"sv, {}, true, false, bookmarks, *history).get_string("state"sv), "error"sv);
        page.received_message("import:abandon"_string, JsonObject {});
        EXPECT_EQ(step("import:start"sv).get_string("state"sv), "error"sv);
        step("import:start"sv, true);
        if (attempt == 0) {
            // Close settings after the first 512 rows, before the last batch commits.
            auto batch = poll("applying"sv);
            EXPECT_EQ(batch.get_bool("lastBookmarks"sv), false);
            EXPECT(bookmarks.root_items().is_empty());
            continue;
        }
        auto counts = poll("done"sv).get_object("result"sv).value();
        EXPECT_EQ(counts.get_integer<int>("history"sv), first ? history_count - 1 : 0);
        EXPECT_EQ(counts.get_integer<int>("bookmarks"sv), first ? bookmark_count : 0);
        if (scale)
            outln("Import first={} total={} ms longest={} us at step {}/{} longest bookmark step={} us", first, total.elapsed(), longest / 1000, slowest_step, step_number, longest_bookmarks / 1000);
    }
    auto url = parse_url("https://fixture.test/1"sv);
    auto reopened = Ladybird::BookmarkStore::create(bookmark_path.constData(), *favicons);
    auto bookmark = reopened.find_bookmark_by_url(url).value();
    EXPECT_EQ(bookmark.date_added.milliseconds_since_epoch(), 123);
    EXPECT_EQ(bookmark.bookmark().title, "Fixture"sv);
    EXPECT_EQ(reopened.root_items().size(), 1u);
    EXPECT_EQ(reopened.root_items().last().folder().children.first().folder().children.size(), static_cast<size_t>(bookmark_count));
    EXPECT_EQ(reopened.root_items().last().folder().children.first().folder().title, "Work / Reading"sv);
    auto entry = history->entry_for_url(url).value();
    EXPECT_EQ(entry.title, "Fixture"sv);
    EXPECT_EQ(entry.visit_count, 7);
    EXPECT_EQ(entry.last_visited_time.milliseconds_since_epoch(), 456);
    auto kept = history->entry_for_url(existing).value();
    EXPECT_EQ(kept.visit_count, 1);
    EXPECT_EQ(kept.last_visited_time.milliseconds_since_epoch(), 222);
}

TEST_CASE(electron_import_skips_legacy_dot_electron_bookmark_ids)
{
    QTemporaryDir source;
    QTemporaryDir destination;
    VERIFY(source.isValid() && destination.isValid());
    auto previous = qgetenv("EPOCH_IMPORT_FROM");
    ScopeGuard restore = [&] {
        if (previous.isNull())
            qunsetenv("EPOCH_IMPORT_FROM");
        else
            qputenv("EPOCH_IMPORT_FROM", previous);
    };
    qputenv("EPOCH_IMPORT_FROM", source.path().toUtf8());
    auto destination_path = destination.path().toUtf8();
    Epoch::init({ destination_path.constData(), static_cast<size_t>(destination_path.size()) });

    {
        QFile file(source.filePath("bookmarks.json"));
        VERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"v":1,"items":[{"id":1,"url":"https://legacy-fixture.test/1","title":"Legacy","at":123,"last":456,"count":1}]})");
    }

    auto favicons = WebView::FaviconStore::create();
    auto bookmark_path = destination.filePath("bookmarks.json").toUtf8();
    auto bookmarks = Ladybird::BookmarkStore::create(bookmark_path.constData(), *favicons);
    JsonObject legacy;
    legacy.set("id"sv, "dot-electron-legacy-1"_string);
    legacy.set("type"sv, "bookmark"_string);
    legacy.set("url"sv, "https://legacy-fixture.test/1"_string);
    legacy.set("title"sv, "Legacy"_string);
    legacy.set("dateAdded"sv, 123);
    legacy.set("lastModified"sv, 123);
    JsonArray seeded;
    seeded.must_append(move(legacy));
    VERIFY(bookmarks.import_items(seeded));
    EXPECT_EQ(bookmarks.root_items().size(), 1u);

    auto database = TRY_OR_FAIL(Database::Database::create(destination_path.constData(), "History"sv));
    VERIFY(MUST(WebView::FaviconStore::migrate_schema(*database)) == Database::MigrationOutcome::Success);
    VERIFY(MUST(WebView::HistoryStore::migrate_schema(*database)) == Database::MigrationOutcome::Success);
    auto history = TRY_OR_FAIL(WebView::HistoryStore::create(*database));

    Ladybird::EpochPage page(0, false, WebView::IsPrivate::No, true);
    auto step = [&](StringView method, bool activated = false) {
        JsonObject data;
        data.set("profile"sv, "legacy"_string);
        return page.import_step(method, move(data), true, activated, bookmarks, *history);
    };
    auto poll = [&](StringView state) {
        QElapsedTimer timer;
        timer.start();
        for (;;) {
            auto result = step("import:status"sv);
            VERIFY(result.get_string("state"sv) != "error"sv && timer.elapsed() < 5000);
            if (result.get_string("state"sv) == state)
                return result;
            if (result.get_string("state"sv) == "working"sv)
                QThread::msleep(1);
        }
    };
    step("import:find"sv);
    poll("ready"sv);
    step("import:start"sv, true);
    auto counts = poll("done"sv).get_object("result"sv).value();
    EXPECT_EQ(counts.get_integer<int>("bookmarks"sv), 0);
    EXPECT_EQ(bookmarks.root_items().size(), 1u);
}

TEST_CASE(bookmark_import_reports_a_failed_atomic_save)
{
    QTemporaryDir directory;
    VERIFY(directory.isValid());
    auto path = directory.filePath("bookmarks.json").toUtf8();
    auto favicons = WebView::FaviconStore::create();
    auto store = Ladybird::BookmarkStore::create(path.constData(), *favicons);
    // A nonempty directory in place of the destination forces commit to fail.
    VERIFY(QFile::remove(path));
    VERIFY(QDir().mkdir(path));
    QFile marker(directory.filePath("bookmarks.json/marker"));
    VERIFY(marker.open(QIODevice::WriteOnly));
    marker.close();
    auto rows = MUST(JsonValue::from_string(R"([{"id":"fixture","type":"bookmark","url":"https://fixture.test/"}])"sv));
    EXPECT(!store.import_items(rows.as_array()));
    EXPECT(store.root_items().is_empty());
    EXPECT(marker.exists());

    int failures = 0;
    store.on_save_failure = [&] { ++failures; };
    auto id = store.add_folder("Offline"_string);
    store.edit_folder(id, "Renamed"_string);
    store.remove_item(id);
    EXPECT_EQ(failures, 3);
    EXPECT(marker.exists());
    VERIFY(marker.remove());
    VERIFY(QDir().rmdir(path));
    store.add_bookmark(parse_url("https://fixture.test/"sv), "Recovered"_string, {});
    EXPECT_EQ(failures, 3);
    auto reopened = Ladybird::BookmarkStore::create(path.constData(), *favicons);
    EXPECT(reopened.is_bookmarked(parse_url("https://fixture.test/"sv)));
}

#ifdef AK_OS_MACOS
class BookmarkImportTestApplication final : public WebView::Application {
    WEB_VIEW_APPLICATION(BookmarkImportTestApplication)

    explicit BookmarkImportTestApplication(Optional<ByteString> binary_directory)
        : WebView::Application(move(binary_directory))
    {
    }

    virtual Core::EventLoop& create_platform_event_loop() override { return Core::EventLoop::current(); }
    virtual bool should_coordinate_browser_process() const override { return false; }
    virtual void create_platform_options(WebView::BrowserOptions& options, WebView::RequestServerOptions&, WebView::WebContentOptions& content_options) override
    {
        options.headless_mode = WebView::HeadlessMode::Test;
        options.disable_sql_database = WebView::DisableSQLDatabase::Yes;
        content_options.is_test_mode = WebView::IsTestMode::Yes;
    }
};

TEST_CASE(import_browser_bookmarks_from_html_files)
{
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    alarm(60);
    ScopeGuard cancel_alarm([] { alarm(0); });
    Core::EventLoop event_loop;
    StringView arguments[] { "TestBookmarkStore"sv, "--temporary-profile"sv };
    auto executable = TRY_OR_FAIL(Core::System::current_executable_path());
    auto binary_directory = LexicalPath::join(LexicalPath::dirname(executable), "Ladybird.app"sv, "Contents"sv, "MacOS"sv).string();
    auto app = TRY_OR_FAIL(BookmarkImportTestApplication::create({ .strings = arguments }, move(binary_directory)));
    auto favicons = WebView::FaviconStore::create();
    auto store = Ladybird::BookmarkStore::create(scratch.filePath("bookmarks.json").toStdString().c_str(), *favicons);
    OwnPtr<Ladybird::BookmarksPage> page;

    WebView::WebUI::add_application_page("bookmarks"_string, "Bookmarks"_string);
    WebView::ApplicationWebUI::set_callbacks({
        .on_open = [&](u64 id, String const&, WebView::IsPrivate) {
            page = make<Ladybird::BookmarksPage>(id, store);
        },
        .on_message = [&](u64, String name, JsonValue data) {
            if (page)
                page->received_message(name, data);
        },
        .on_close = [&](u64) { page = nullptr; },
    });
    ScopeGuard reset_callbacks([] { WebView::ApplicationWebUI::set_callbacks({}); });

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 800, 600 });
    auto url = URL::URL::about("bookmarks"sv);
    bool loaded = false;
    view->on_load_finish = [&](auto const& finished_url) { loaded = finished_url == url; };
    view->load_from_browser_ui(url);
    event_loop.spin_until([&] { return loaded && page; });
    view->on_load_finish = {};

    struct Fixture {
        StringView html;
        StringView folder;
        StringView nested_folder;
        StringView title;
        StringView url;
    };
    Fixture fixtures[] {
        {
            R"HTML(<!DOCTYPE NETSCAPE-Bookmark-file-1>
                <TITLE>Bookmarks</TITLE><H1>Bookmarks</H1>
                <DL><p><DT><H3 ADD_DATE="1700000000" PERSONAL_TOOLBAR_FOLDER="true">Bookmarks bar</H3>
                <DL><p><DT><H3>Chrome research</H3>
                <DL><p><DT><A HREF="https://example.com/chrome" ADD_DATE="1700000000">Chrome article</A>
                </DL><p></DL><p></DL><p>)HTML"sv,
            "Bookmarks bar"sv, "Chrome research"sv, "Chrome article"sv, "https://example.com/chrome"sv,
        },
        {
            R"HTML(<!DOCTYPE NETSCAPE-Bookmark-file-1>
                <META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">
                <TITLE>Bookmarks</TITLE><H1>Bookmarks Menu</H1>
                <DL><p><DT><H3>Mozilla Firefox</H3>
                <DL><p><DT><H3>Firefox research</H3>
                <DL><p><HR><DT><A HREF="https://example.org/firefox" ICON="data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+jRZkAAAAASUVORK5CYII=">Firefox article</A>
                <DD>A bookmark description
                </DL><p></DL><p></DL><p>)HTML"sv,
            "Mozilla Firefox"sv, "Firefox research"sv, "Firefox article"sv, "https://example.org/firefox"sv,
        },
        {
            R"HTML(<!DOCTYPE NETSCAPE-Bookmark-file-1>
                <TITLE>Bookmarks</TITLE><H1>Bookmarks</H1>
                <DL><p><DT><H3 FOLDED>Favorites</H3>
                <DL><p><DT><H3 FOLDED>Safari research</H3>
                <DL><p><DT><A HREF="https://example.net/safari?x=1&amp;y=2">Safari &amp; Web</A>
                </DL><p></DL><p></DL><p>)HTML"sv,
            "Favorites"sv, "Safari research"sv, "Safari & Web"sv, "https://example.net/safari?x=1&y=2"sv,
        },
    };

    Utf16String title;
    view->on_title_change = [&](Utf16String const& value) { title = value; };
    for (auto const& fixture : fixtures) {
        auto initial_count = store.root_items().size();
        title = {};
        auto html = JsonValue(MUST(String::from_utf8(fixture.html))).serialized();
        view->run_javascript(MUST(String::formatted(R"JS(
            (() => {{
                document.title = 'Importing bookmarks';
                const input = document.getElementById('import-file');
                try {{
                    const transfer = new DataTransfer();
                    transfer.items.add(new File([{}], 'bookmarks.html', {{ type: 'text/html' }}));
                    input.files = transfer.files;
                    if (input.files.length !== 1 || input.files[0].name !== 'bookmarks.html')
                        throw new Error('Assigned FileList is missing the export');
                }} catch (error) {{
                    document.title = 'Import setup failed: ' + error.message;
                    return;
                }}
                input.dispatchEvent(new Event('change'));
                clearTimeout(window.bookmarkImportTimeout);
                window.bookmarkImportTimeout = setTimeout(() => document.title = 'Import did not reach BookmarkStore', 5000);
            }})();
        )JS", html)));
        event_loop.spin_until([&] { return store.root_items().size() > initial_count || (!title.is_empty() && title != "Importing bookmarks"sv); });
        if (store.root_items().size() != initial_count + 1) {
            warnln("Bookmark HTML import failed for {}: {}", fixture.folder, title);
            FAIL("Expected one imported bookmarks folder");
            return;
        }

        auto const& imported = store.root_items().last();
        EXPECT(imported.is_folder());
        if (!imported.is_folder())
            return;
        EXPECT_EQ(imported.folder().title, "Imported Bookmarks"_string);
        auto const* children = &imported.folder().children;
        for (auto expected : { fixture.folder, fixture.nested_folder }) {
            EXPECT_EQ(children->size(), 1u);
            if (children->size() != 1)
                return;
            auto const& folder = children->first();
            EXPECT(folder.is_folder());
            if (!folder.is_folder())
                return;
            EXPECT_EQ(folder.folder().title, MUST(String::from_utf8(expected)));
            children = &folder.folder().children;
        }
        EXPECT_EQ(children->size(), 1u);
        if (children->size() != 1)
            return;
        auto const& item = children->first();
        EXPECT(item.is_bookmark());
        if (!item.is_bookmark())
            return;
        EXPECT_EQ(item.bookmark().title, MUST(String::from_utf8(fixture.title)));
        EXPECT_EQ(item.bookmark().url, parse_url(fixture.url));
    }
}
#endif
