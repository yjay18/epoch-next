/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/ScopeGuard.h>
#include <Dot/Dot.h>
#include <Dot/DotPage.h>
#include <LibDatabase/Database.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/FaviconStore.h>
#include <LibWebView/HistoryStore.h>
#include <UI/Qt/BookmarkStore.h>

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
    auto previous = qgetenv("DOT_IMPORT_FROM");
    ScopeGuard restore = [&] {
        if (previous.isNull())
            qunsetenv("DOT_IMPORT_FROM");
        else
            qputenv("DOT_IMPORT_FROM", previous);
    };
    qputenv("DOT_IMPORT_FROM", source.path().toUtf8());
    auto destination_path = destination.path().toUtf8();
    Dot::init({ destination_path.constData(), static_cast<size_t>(destination_path.size()) });
    bool scale = qEnvironmentVariableIsSet("DOT_IMPORT_SCALE_TEST");
    int history_count = scale ? 200000 : 2;
    int bookmark_count = scale ? 10000 : 1;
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
    Ladybird::DotPage page(0, false, WebView::IsPrivate::No, true);
    {
        auto previous_home = qgetenv("HOME");
        ScopeGuard restore_home = [&] {
            if (previous_home.isNull())
                qunsetenv("HOME");
            else
                qputenv("HOME", previous_home);
            qputenv("DOT_IMPORT_FROM", source.path().toUtf8());
        };
        qputenv("HOME", destination_path);
        qunsetenv("DOT_IMPORT_FROM");
        JsonObject spoofed;
        spoofed.set("temporary"sv, false);
        page.import_step("import:find"sv, move(spoofed), true, false, bookmarks, *history);
        QElapsedTimer timeout;
        timeout.start();
        for (;;) {
            auto result = page.import_step("import:status"sv, {}, true, false, bookmarks, *history);
            if (result.get_string("state"sv) != "working"sv) {
                EXPECT_EQ(result.get_string("message"sv), "Set DOT_IMPORT_FROM to use import in a temporary profile"sv);
                break;
            }
            VERIFY(timeout.elapsed() < 5000);
            QThread::msleep(1);
        }
    }
    for (bool first : { true, false }) {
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
        Ladybird::DotPage other_page(1, false, WebView::IsPrivate::No, true);
        EXPECT_EQ(other_page.import_step("import:status"sv, {}, true, false, bookmarks, *history).get_string("state"sv), "error"sv);
        page.received_message("import:abandon"_string, JsonObject {});
        EXPECT_EQ(step("import:start"sv).get_string("state"sv), "error"sv);
        step("import:start"sv, true);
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
    EXPECT_EQ(reopened.root_items().last().folder().children.first().folder().title, "Work / Reading"sv);
    auto entry = history->entry_for_url(url).value();
    EXPECT_EQ(entry.title, "Fixture"sv);
    EXPECT_EQ(entry.visit_count, 7);
    EXPECT_EQ(entry.last_visited_time.milliseconds_since_epoch(), 456);
    auto kept = history->entry_for_url(existing).value();
    EXPECT_EQ(kept.visit_count, 1);
    EXPECT_EQ(kept.last_visited_time.milliseconds_since_epoch(), 222);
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
}
