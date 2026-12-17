/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserCards.h>
#include <Epoch/Spaces.h>
#include <LibURL/Parser.h>
#include <LibWebView/HistoryStore.h>
#include <QList>
#include <QPointer>
#include <QTimer>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/RemoteDownloads.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

// Borrow the native records. The full downloads page also copies segment
// progress, destination paths and URLs. This card needs none of those.
class DashboardDownloads {
public:
    static JsonArray rows()
    {
        JsonArray list;
        using Status = WebView::FileDownloader::DownloadStatus;
        for (auto const& d : RemoteDownloads::the().m_downloads.in_reverse()) {
            if (d.is_private == WebView::IsPrivate::Yes)
                continue;
            JsonObject row;
            row.set("private"sv, false);
            row.set("name"sv, String::from_utf8_with_replacement_character(d.destination.basename(), String::WithBOMHandling::No));
            row.set("at"sv, d.created_time.milliseconds_since_epoch());
            row.set("received"sv, d.downloaded_size);
            if (d.total_size.has_value())
                row.set("total"sv, *d.total_size);
            switch (d.status) {
            case Status::InProgress:
                row.set("status"sv, "running"_string);
                break;
            case Status::Paused:
                row.set("status"sv, "paused"_string);
                break;
            case Status::Completed:
                row.set("status"sv, "complete"_string);
                break;
            case Status::Canceled:
                row.set("status"sv, "canceled"_string);
                break;
            case Status::Failed:
                row.set("status"sv, "failed"_string);
                break;
            }
            list.must_append(AK::move(row));
            if (list.size() >= 128)
                break;
        }
        return list;
    }
};

namespace BrowserCards {

namespace {

JsonObject failure()
{
    JsonObject result;
    result.set("ok"sv, false);
    result.set("message"sv, "Activate this dashboard to refresh it."_string);
    return result;
}

class Snapshot {
public:
    void append(String address, String title, String key, i64 time, Tab* tab = nullptr)
    {
        size_t count = address.bytes().size() + title.bytes().size() + key.bytes().size();
        if (count > 6500 || m_size + count > 300 * KiB)
            return;
        m_size += count;
        JsonObject row;
        row.set("identity"sv, AK::move(key));
        row.set("address"sv, address);
        row.set("title"sv, AK::move(title));
        row.set("at"sv, time);
        row.set("private"sv, false);
        if (tab) {
            row.set("asleep"sv, !tab->is_loaded());
            row.set("pinned"sv, tab->is_pinned());
        }
        m_rows.must_append(AK::move(row));
        m_targets.append({ AK::move(address), tab });
    }

    void bookmarks(Vector<BookmarkItem> const& folder, int depth = 0)
    {
        if (depth > 24)
            return;
        for (auto const& item : folder.in_reverse()) {
            if (m_visited++ >= 512 || m_rows.size() >= 256)
                break;
            if (item.is_folder())
                bookmarks(item.folder().children, depth + 1);
            else if (!item.bookmark().url.includes_credentials())
                append(item.bookmark().url.serialize(), item.bookmark().title.value_or(String {}), item.id, item.date_added.milliseconds_since_epoch());
        }
    }

    JsonObject resolve(BrowserWindow& window, StringView kind, Optional<String> const& key)
    {
        JsonObject request;
        request.set("kind"sv, MUST(String::from_utf8(kind)));
        request.set("rows"sv, kind == "downloads"sv ? DashboardDownloads::rows() : AK::move(m_rows));
        request.set("private"sv, false);
        if (key.has_value())
            request.set("key"sv, *key);
        auto result = Epoch::answer("dashboard:browserRows"sv, AK::move(request));
        if (!result.has_value() || !result->is_object())
            return failure();
        auto const& reply = result->as_object();
        if (!key.has_value() || reply.get_bool("ok"sv) != true)
            return reply;
        auto index = reply.get_integer<size_t>("index"sv);
        if (!index.has_value() || *index >= m_targets.size())
            return failure();
        auto const& target = m_targets[*index];
        if (kind == "tabs"sv) {
            if (!target.tab || target.tab->epoch_snapshot_url().serialize() != target.address)
                return failure();
            auto slot = window.tab_index(target.tab);
            if (slot < 0)
                return failure();
            window.activate_tab(slot);
        } else {
            auto url = URL::Parser::basic_parse(target.address);
            if (!url.has_value() || url->includes_credentials() || !url->scheme().is_one_of("http"sv, "https"sv))
                return failure();
            if (!window.activate_tab_with_url(*url, URL::ExcludeFragment::No))
                window.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        }
        JsonObject ok;
        ok.set("ok"sv, true);
        return ok;
    }

private:
    struct Target {
        String address;
        QPointer<Tab> tab;
    };
    Vector<Target> m_targets;
    JsonArray m_rows;
    size_t m_size { 0 };
    size_t m_visited { 0 };
};

class Observer;
QList<Observer*> listeners;

class Observer final : public BookmarkStoreObserver
    , public RemoteDownloadsObserver {
    AK_ALLOC_WITH_KMALLOC;

public:
    explicit Observer(Epoch::PageMessageSender send)
        : BookmarkStoreObserver(Application::bookmark_store())
        , m_send(AK::move(send))
    {
        listeners.append(this);
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, [this] {
            auto changes = exchange(m_dirty, {});
            if (!m_view || !m_view->isVisible())
                return;
            for (auto const& kind : changes) {
                JsonObject event;
                event.set("event"sv, "dashboard:source"_string);
                event.set("data"sv, kind);
                m_send("epoch:event"_string, event);
            }
        });
    }
    ~Observer() override { listeners.removeOne(this); }
    void track(WebContentView& view, StringView kind)
    {
        m_view = &view;
        m_kinds.set(MUST(String::from_utf8(kind)));
    }
    void changed(StringView kind)
    {
        if (!m_view || !m_view->isVisible() || !m_kinds.contains(kind))
            return;
        m_dirty.set(MUST(String::from_utf8(kind)));
        if (!m_timer.isActive())
            m_timer.start(kind == "downloads"sv ? 450 : 125);
    }
    void tab_changed(Tab& tab)
    {
        if (m_view && tab.window() == m_view->window())
            changed("tabs"sv);
    }
    void bookmarks_changed() override { changed("bookmarks"sv); }
    void download_added(RemoteDownloads::Download const& d) override { download_updated(d); }
    void download_updated(RemoteDownloads::Download const& d) override { download_removed(d.id, d.is_private); }
    void download_removed(u64, WebView::IsPrivate priv) override
    {
        if (priv == WebView::IsPrivate::No)
            changed("downloads"sv);
    }

private:
    QPointer<WebContentView> m_view;
    Epoch::PageMessageSender m_send;
    QTimer m_timer;
    HashTable<String> m_kinds;
    HashTable<String> m_dirty;
};

}

void visits_changed()
{
    for (auto* observer : listeners) {
        observer->changed("recent"sv);
        observer->changed("tabs"sv);
    }
}

void tabs_changed(Tab& tab)
{
    for (auto* observer : listeners)
        observer->tab_changed(tab);
}

JsonObject read(BrowserWindow& window, StringView kind, Optional<String> const& key)
{
    if (window.is_private() == WebView::IsPrivate::Yes || !window.current_tab())
        return failure();
    if (kind == "spend"sv && !key.has_value()) {
        auto usage = Epoch::answer("dashboard:browserUsage"sv, JsonObject {});
        return usage.has_value() && usage->is_object() ? usage->as_object() : failure();
    }
    Snapshot snapshot;
    if (kind == "bookmarks"sv)
        snapshot.bookmarks(Application::bookmark_store().root_items());
    else if (kind == "recent"sv) {
        for (auto& visit : Application::history_store().recent_pages(48)) {
            auto time = visit.visited_at.milliseconds_since_epoch();
            snapshot.append(AK::move(visit.url), AK::move(visit.title), String::number(time), time);
        }
    } else if (kind == "tabs"sv) {
        for (int i = 0; i < window.tab_count() && i < 512; ++i) {
            auto* tab = window.tab_at(i);
            if (!tab || tab == window.current_tab())
                continue;
            auto url = tab->epoch_snapshot_url();
            if (url.includes_credentials() || !url.scheme().is_one_of("http"sv, "https"sv))
                continue;
            auto identity = tab->session_tab_id();
            if (!identity.has_value())
                continue;
            snapshot.append(url.serialize(), ak_string_from_qstring(tab->title().left(300)), MUST(String::formatted("{}", *identity)), tab->property("epochVisited").toLongLong(), tab);
        }
    } else if (kind != "downloads"sv)
        return failure();
    return snapshot.resolve(window, kind, key);
}

Epoch::DashboardBridge::BrowserSource for_page(u64 page, Epoch::PageMessageSender send)
{
    return [page, send = AK::move(send), listener = OwnPtr<Observer> {}](StringView kind, Optional<String> const& key) mutable {
        auto* window = regular_window_for_epoch_page(page);
        if (!window)
            return failure();
        if (!listener)
            listener = make<Observer>(AK::move(send));
        listener->track(window->view(), kind);
        return read(*window, kind, key);
    };
}

}
}
