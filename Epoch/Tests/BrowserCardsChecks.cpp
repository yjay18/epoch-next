/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "LocalPages.h"
#include "WindowChecks.h"
#include "WindowShot.h"
#include "WindowWait.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserCards.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Trail.h>
#include <LibWebView/HistoryStore.h>
#include <QElapsedTimer>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/RemoteDownloads.h>
#include <UI/Qt/Tab.h>

namespace Ladybird {

void check_browser_cards(Application& app)
{
    using namespace WindowTest;
    VERIFY(app.profile_is_temporary() && QGuiApplication::platformName() == "offscreen");
    int loads = 0;
    LocalPages site([&](StringView path) {
        if (path != "/favicon.ico"sv)
            ++loads;
        auto name = path == "/map"sv ? "Coastal map"sv : path == "/book"sv ? "Birds of the inlet"sv
            : path == "/saved"sv                                           ? "Guide to sea glass"sv
                                                                           : "Tide book"sv;
        return ByteString::formatted("<!doctype html><link rel=icon href=data:,><title>{}</title><h1>{}</h1>", name, name);
    });
    auto& host = app.new_window({ site.url("/map"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, ShowWindow::No);
    host.resize(1280, 920);
    host.setAttribute(Qt::WA_DontShowOnScreen);
    host.show();
    host.activateWindow();
    app.set_active_window(host);
    until("start at map"sv, [&] { return host.view().title() == "Coastal map"sv && !host.view().is_loading(); });
    auto* original = host.current_tab();
    auto& sleeper = host.create_deferred_tab(site.url("/saved"sv), BrowserWindow::TabLocation::end(), "Guide to sea glass");
    auto& untouched = host.create_deferred_tab(site.url("/tides"sv), BrowserWindow::TabLocation::end(), "Tide book");
    auto& bookmarks = Application::bookmark_store();
    auto shelf = bookmarks.add_folder("Field guides"_string);
    auto book = site.url("/book"sv);
    bookmarks.add_bookmark(book, "Birds of the inlet"_string, {}, shelf);
    bookmarks.add_bookmark(site.url("/login"sv), "Sign in"_string, {});
    auto& history = Application::history_store();
    auto visit = site.url("/recent?lang=fr#section"sv);
    history.record_visit(visit, "Coastal forecast"_string);
    auto& downloads = RemoteDownloads::the();
    using Status = WebView::FileDownloader::DownloadStatus;
    Hub::DownloadState transfer;
    transfer.id = 843;
    transfer.is_private = WebView::IsPrivate::No;
    transfer.url = site.url("/private-path?lang=fr"sv);
    transfer.destination = "/private-path/Chart.pdf";
    transfer.total_size = 8000;
    transfer.downloaded_size = 560;
    transfer.status = Status::InProgress;
    transfer.created_time = UnixDateTime::now();
    downloads.did_add(transfer);
    Hub::DownloadState hidden;
    hidden.id = 844;
    hidden.is_private = WebView::IsPrivate::Yes;
    hidden.url = site.url("/hidden"sv);
    hidden.destination = "/private-path/Private.txt";
    hidden.status = Status::Completed;
    downloads.did_add(hidden);
    auto get = [](StringView what, JsonObject p) {
        auto result = Epoch::answer(what, AK::move(p));
        VERIFY(result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true);
        return JsonObject(result->as_object());
    };
    auto state = get("dashboard:get"sv, {});
    auto fields = MUST(JsonValue::from_string(R"({"id":"work","name":"Work","scene":"coast","widgets":["tabs","downloads","recent","bookmarks","spend","focus"]})"sv)).as_object();
    fields.set("revision"sv, state.get_object("board"sv)->get_string("revision"sv).value());
    get("dashboard:layout"sv, AK::move(fields));
    VERIFY(handle_epoch_command(host.view(), "/work"sv));
    until("dashboard"sv, [&] { return host.view().title() == "Work · Dashboard"sv && !host.view().is_loading(); });
    auto* board = host.current_tab();
    auto show = [&] {
        app.set_active_window(host);
        host.activateWindow();
        host.activate_tab(host.tab_index(board));
        settle(400);
    };
    auto list = [&](StringView kind) {
        auto result = BrowserCards::read(host, kind);
        VERIFY(result.get_bool("ok"sv) == true);
        auto raw = result.serialized();
        EXPECT(!raw.contains("/private-path"sv) && !raw.contains("Private.txt"sv) && !raw.contains("lang=fr"sv) && !raw.contains("Sign in"sv));
        return JsonArray(*result.get_array("items"sv));
    };
    auto choose = [&](StringView kind, JsonArray const& rows, StringView title) -> String {
        for (auto const& item : rows.values()) {
            auto const& row = item.as_object();
            if (row.get_string("title"sv) == title)
                return row.get_string("key"sv).value();
        }
        warnln("Missing {} card row {}", kind, title);
        VERIFY_NOT_REACHED();
    };
    settle(500);
    auto tabs = list("tabs"sv);
    VERIFY(tabs.size() == 3);
    auto first = choose("tabs"sv, tabs, "Coastal map"sv);
    auto sleeping = choose("tabs"sv, tabs, "Guide to sea glass"sv);
    auto history_key = choose("recent"sv, list("recent"sv), "Coastal forecast"sv);
    auto book_key = choose("bookmarks"sv, list("bookmarks"sv), "Birds of the inlet"sv);
    EXPECT_EQ(list("downloads"sv).size(), 1u);
    EXPECT(list("downloads"sv).at(0).as_object().get_u32("progress"sv) == 7u);
    EXPECT(BrowserCards::read(host, "spend"sv).get_bool("enabled"sv) == false);
    EXPECT(!sleeper.is_loaded() && !untouched.is_loaded());
    EXPECT_EQ(loads, 1);
    save_test_window(host, "cards-before");
    transfer.downloaded_size = 6160;
    downloads.did_update(transfer);
    bookmarks.add_bookmark(site.url("/tides"sv), "Tide tables"_string, {});
    settle(800);
    EXPECT_EQ(list("bookmarks"sv).size(), 2u);
    EXPECT(list("downloads"sv).at(0).as_object().get_u32("progress"sv) == 77u);
    save_test_window(host, "cards-updated");
    // Click through the real WebUI rather than passing a URL to the browser.
    // The first row is the loaded map. The next is a sleeping tab.
    auto row_y = 72 + qBound(150., board->view().width() * .144, 190.) + 21 + 15 + 32 + 10 + 19;
    click(board->view(), { 137., row_y });
    until("active tab from WebUI"sv, [&] { return host.current_tab() == original; });
    EXPECT_EQ(loads, 1);
    show();
    click(board->view(), { 137., row_y + 40 });
    until("sleeping tab from WebUI"sv, [&] { return host.current_tab() == &sleeper && sleeper.view().title() == "Guide to sea glass"sv; });
    EXPECT(!untouched.is_loaded());
    EXPECT_EQ(loads, 2);
    show();
    host.move_tab(host.tab_index(original), host.tab_count() - 1);
    EXPECT(BrowserCards::read(host, "tabs"sv, first).get_bool("ok"sv) == true);
    EXPECT_EQ(host.current_tab(), original);
    original->navigate(site.url("/new"sv));
    until("navigate away"sv, [&] { return !host.view().is_loading() && host.view().title() == "Tide book"sv; });
    show();
    EXPECT(BrowserCards::read(host, "tabs"sv, first).get_bool("ok"sv) == false);
    EXPECT(BrowserCards::read(host, "tabs"sv, sleeping).get_bool("ok"sv) == true);
    EXPECT_EQ(host.current_tab(), &sleeper);
    show();
    history.remove_entry_for_url(visit, WebView::RemoveHistoryEntryEngagements::Yes);
    epoch_clear_trails();
    EXPECT(BrowserCards::read(host, "recent"sv, history_key).get_bool("ok"sv) == false);
    auto count = loads;
    EXPECT(BrowserCards::read(host, "bookmarks"sv, book_key).get_bool("ok"sv) == true);
    until("bookmark navigation"sv, [&] { return host.view().url() == book && !host.view().is_loading(); });
    EXPECT_EQ(loads, count + 1);
    show();
    auto n = host.tab_count();
    EXPECT(BrowserCards::read(host, "bookmarks"sv, book_key).get_bool("ok"sv) == true);
    EXPECT_EQ(host.tab_count(), n);
    EXPECT_EQ(loads, count + 1);
    show();
    auto bookmark = bookmarks.find_bookmark_by_url(book);
    VERIFY(bookmark.has_value());
    auto book_id = bookmark->id;
    bookmarks.edit_bookmark(book_id, site.url("/changed"sv), "Birds of the inlet"_string, {});
    EXPECT(BrowserCards::read(host, "bookmarks"sv, book_key).get_bool("ok"sv) == false);
    EXPECT(!untouched.is_loaded());
    auto& priv = app.new_window({ URL::URL::about("blank"sv) }, {}, BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::Yes, {}, ShowWindow::No);
    for (auto kind : { "recent"sv, "bookmarks"sv, "downloads"sv, "tabs"sv, "spend"sv })
        EXPECT(BrowserCards::read(priv, kind).get_bool("ok"sv) == false);
    delete &priv;
    downloads.did_remove(843, WebView::IsPrivate::No);
    downloads.did_remove(844, WebView::IsPrivate::Yes);
    EXPECT(list("downloads"sv).is_empty());
    dbgln("Native cards: 7% to 77% download, hidden private items, 0 GETs for dashboard reads, 1 on selecting a sleeping tab and 1 on first bookmark open. {} fixture requests.", loads);
    delete &host;
    settle(120);
}

}
