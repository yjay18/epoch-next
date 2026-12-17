/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <AK/Vector.h>
#include <Epoch/Epoch.h>
#include <Epoch/Restyle.h>
#include <LibCore/Promise.h>
#include <LibURL/Origin.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QPointer>
#include <QTimer>

namespace Ladybird {
namespace {

constexpr int SENSITIVE_RECHECK_MS = 750;

struct RestyleState {
    u64 sender_token { 0 };
    bool hub_synced { false };
    HashTable<String> active_origins;
    Vector<QPointer<Tab>> active_tabs;
    QPointer<QTimer> check_timer;
};

RestyleState& state()
{
    static NeverDestroyed<RestyleState> s_state;
    return *s_state;
}

bool is_allowed_tab(Tab const& tab)
{
    return tab.is_loaded() && tab.view().is_private() == WebView::IsPrivate::No && !Application::the().profile_is_temporary();
}

void prune_inactive_tabs()
{
    state().active_tabs.remove_all_matching([](QPointer<Tab> const& tab) {
        return tab.isNull();
    });
}

void update_check_timer()
{
    prune_inactive_tabs();
    auto& s = state();
    if (s.active_tabs.is_empty()) {
        if (s.check_timer)
            s.check_timer->stop();
        return;
    }
    if (!s.check_timer) {
        s.check_timer = new QTimer(qApp);
        s.check_timer->setInterval(SENSITIVE_RECHECK_MS);
        QObject::connect(s.check_timer, &QTimer::timeout, qApp, [] {
            prune_inactive_tabs();
            auto tabs = state().active_tabs;
            for (auto const& guard : tabs) {
                if (!guard || !guard->isVisible() || !is_allowed_tab(*guard) || !guard->url().scheme().is_one_of("http"sv, "https"sv))
                    continue;
                guard->view().request_epoch_page_tool("restyle:check"_string)->when_resolved([guard](String const& reply) {
                    if (!guard)
                        return;
                    auto parsed = JsonValue::from_string(reply);
                    if (parsed.is_error() || !parsed.value().is_object())
                        return;
                    auto const& obj = parsed.value().as_object();
                    if (obj.get_bool("sensitive"sv).value_or(false) || !obj.get_bool("applied"sv).value_or(true)) {
                        state().active_tabs.remove_all_matching([&](QPointer<Tab> const& entry) { return entry.data() == guard.data(); });
                        update_check_timer();
                    }
                });
            }
        });
    }
    if (!s.check_timer->isActive())
        s.check_timer->start();
}

void track_tab(Tab& tab)
{
    prune_inactive_tabs();
    auto& tabs = state().active_tabs;
    for (auto const& existing : tabs) {
        if (existing.data() == &tab) {
            update_check_timer();
            return;
        }
    }
    tabs.append(&tab);
    update_check_timer();
}

bool untrack_tab(Tab const& tab)
{
    bool removed = false;
    state().active_tabs.remove_all_matching([&](QPointer<Tab> const& existing) {
        if (existing.data() == &tab) {
            removed = true;
            return true;
        }
        return existing.isNull();
    });
    update_check_timer();
    return removed;
}

void sync_hub_restyle_styles()
{
    auto& s = state();
    s.active_origins.clear();
    Vector<String> origins;
    Vector<String> css_list;
    if (!Application::the().profile_is_temporary()) {
        if (auto reply = Epoch::answer("restyle:activeList"sv, JsonObject {}); reply.has_value() && reply->is_object()) {
            if (auto arr = reply->as_object().get_array("styles"sv); arr.has_value()) {
                for (auto const& item : arr->values()) {
                    if (!item.is_object())
                        continue;
                    auto origin = item.as_object().get_string("origin"sv);
                    auto css = item.as_object().get_string("css"sv);
                    if (!origin.has_value() || !css.has_value() || origin->is_empty() || css->is_empty())
                        continue;
                    s.active_origins.set(*origin);
                    origins.append(origin.release_value());
                    css_list.append(css.release_value());
                }
            }
        }
    }
    auto* hub = HubConnection::the_if_connected();
    if (!hub)
        return;
    hub->async_epoch_set_restyle_styles(move(origins), move(css_list));
    s.hub_synced = true;
}

void sync_all_epoch_restyles()
{
    sync_hub_restyle_styles();
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(widget);
        if (!window || window->is_private() == WebView::IsPrivate::Yes)
            continue;
        for (int i = 0; i < window->tab_count(); ++i) {
            if (auto* tab = window->tab_at(i)) {
                sync_epoch_restyle(*tab);
                tab->refresh_site_settings_popover();
            }
        }
    }
}

}

void install_epoch_restyle()
{
    auto& s = state();
    if (s.sender_token != 0)
        return;
    s.hub_synced = false;
    s.sender_token = Epoch::register_page_sender([](String const& name, JsonValue const& data) {
        auto event = data.is_object() ? data.as_object().get_string("event"sv).value_or(name) : name;
        if (event == "restyle:changed"sv)
            sync_all_epoch_restyles();
    });
    QTimer::singleShot(0, qApp, [] {
        if (state().sender_token != 0 && !state().hub_synced)
            sync_hub_restyle_styles();
    });
}

void shutdown_epoch_restyle()
{
    auto& s = state();
    if (s.sender_token != 0)
        Epoch::unregister_page_sender(exchange(s.sender_token, 0));
    if (s.check_timer) {
        s.check_timer->stop();
        s.check_timer->deleteLater();
        s.check_timer = nullptr;
    }
    s.active_tabs.clear();
    s.active_origins.clear();
    s.hub_synced = false;
}

void sync_epoch_restyle(Tab& tab)
{
    if (!is_allowed_tab(tab)) {
        untrack_tab(tab);
        return;
    }
    if (!state().hub_synced)
        sync_hub_restyle_styles();

    auto url = tab.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials() || url.serialize().bytes().size() > 4096) {
        untrack_tab(tab);
        return;
    }

    JsonObject query;
    query.set("url"sv, url.serialize());
    query.set("title"sv, ak_string_from_qstring(tab.title().left(1200)));
    query.set("_private"sv, false);
    query.set("_temporary"sv, false);

    auto reply = Epoch::answer("restyle:forPage"sv, move(query));
    if (!reply.has_value() || !reply->is_object())
        return;

    auto const& obj = reply->as_object();
    bool apply = obj.get_bool("apply"sv).value_or(false);
    auto origin = obj.get_string("origin"sv).value_or(String {});
    auto css = obj.get_string("css"sv);

    if (apply && css.has_value() && !css->is_empty()) {
        state().active_origins.set(origin);
        track_tab(tab);
        JsonObject payload;
        payload.set("css"sv, css.release_value());
        QPointer<Tab> guard(&tab);
        auto command = MUST(String::formatted("restyle:apply:{}", payload.serialized()));
        tab.view().request_epoch_page_tool(move(command))->when_resolved([guard](String const& result) {
            if (!guard)
                return;
            auto parsed = JsonValue::from_string(result);
            if (parsed.is_error() || !parsed.value().is_object())
                return;
            auto const& res = parsed.value().as_object();
            if (res.get_bool("sensitive"sv).value_or(false) || !res.get_bool("applied"sv).value_or(false))
                untrack_tab(*guard);
        });
        return;
    }

    bool was_tracked = untrack_tab(tab);
    if (was_tracked || (!origin.is_empty() && state().active_origins.contains(origin)))
        (void)tab.view().request_epoch_page_tool("restyle:clear"_string);
}

void clear_epoch_restyle_for_view(WebContentView& view)
{
    bool tracked = false;
    state().active_tabs.remove_all_matching([&](QPointer<Tab> const& entry) {
        if (!entry)
            return true;
        if (&entry->view() == &view) {
            tracked = true;
            return true;
        }
        return false;
    });
    update_check_timer();
    if (view.is_private() == WebView::IsPrivate::Yes || Application::the().profile_is_temporary())
        return;
    if (tracked || view.url().scheme().is_one_of("http"sv, "https"sv))
        (void)view.request_epoch_page_tool("restyle:clear"_string);
}

RestyleSiteState epoch_restyle_site_state(Tab const& tab)
{
    if (!is_allowed_tab(tab))
        return {};
    auto url = tab.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials() || url.serialize().bytes().size() > 4096)
        return {};
    auto origin = url.origin().serialize();
    JsonObject query;
    query.set("origin"sv, origin);
    query.set("_private"sv, false);
    query.set("_temporary"sv, false);
    auto reply = Epoch::answer("restyle:state"sv, move(query));
    if (!reply.has_value() || !reply->is_object())
        return {};
    auto const& obj = reply->as_object();
    return {
        .visible = obj.get_bool("hasSaved"sv).value_or(false),
        .enabled = obj.get_bool("enabled"sv).value_or(false),
        .origin = move(origin),
    };
}

void set_epoch_restyle_enabled(Tab& tab, String const& origin, bool enabled)
{
    if (!is_allowed_tab(tab) || origin.is_empty())
        return;
    JsonObject payload;
    payload.set("origin"sv, origin);
    payload.set("enabled"sv, enabled);
    payload.set("_private"sv, false);
    payload.set("_temporary"sv, false);
    (void)Epoch::answer("restyle:setEnabled"sv, move(payload));
}

void remove_epoch_restyle(Tab& tab, String const& origin)
{
    if (!is_allowed_tab(tab) || origin.is_empty())
        return;
    JsonObject payload;
    payload.set("origin"sv, origin);
    payload.set("_private"sv, false);
    payload.set("_temporary"sv, false);
    (void)Epoch::answer("restyle:remove"sv, move(payload));
}

}
