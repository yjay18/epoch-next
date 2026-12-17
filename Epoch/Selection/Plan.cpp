/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/Selection/Plan.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <Epoch/TabVolume.h>
#include <QSet>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Selection {

JsonObject strip(BrowserWindow& window, bool groups)
{
    JsonObject data;
    data.set("private"sv, window.is_private() == WebView::IsPrivate::Yes);
    data.set("count"sv, window.tab_count());
    data.set("pinned"sv, window.pinned_tab_count());
    data.set("pairs"sv, epoch_split_slots(window));
    if (groups && window.is_private() == WebView::IsPrivate::No)
        data.set("groups"sv, epoch_group_slots(window));
    JsonArray hidden;
    auto* bar = window.tab_widget().tab_bar();
    for (int i = 0; i < window.tab_count(); ++i) {
        if (!bar->isTabVisible(i))
            hidden.must_append(i);
    }
    data.set("hidden"sv, AK::move(hidden));
    return data;
}

JsonObject request(BrowserWindow& window, Tabs const& tabs, bool details)
{
    JsonObject data;
    data.set("strip"sv, strip(window, details));
    data.set("active"sv, window.tab_index(window.current_tab()));
    JsonArray selected;
    JsonArray loaded;
    JsonArray muted;
    JsonArray pages;
    QSet<Tab*> chosen;
    for (auto const& tab : tabs)
        if (tab)
            chosen.insert(tab);
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        auto included = chosen.contains(tab);
        if (included)
            selected.must_append(i);
        if (!details)
            continue;
        if (tab->is_loaded())
            loaded.must_append(i);
        if (!included)
            continue;
        auto const& url = tab->epoch_snapshot_url();
        if (url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials())
            pages.must_append(i);
        if (epoch_tab_muted(*tab))
            muted.must_append(i);
    }
    data.set("selected"sv, AK::move(selected));
    if (details) {
        data.set("loaded"sv, AK::move(loaded));
        data.set("muted"sv, AK::move(muted));
        data.set("pages"sv, AK::move(pages));
    }
    return data;
}

JsonObject decide(StringView method, JsonObject request)
{
    auto result = Epoch::answer(method, AK::move(request));
    if (result.has_value() && result->is_object())
        return AK::move(result->as_object());
    return {};
}

std::shared_ptr<Snapshot> Snapshot::create(BrowserWindow& host, Tabs const& tabs)
{
    if (!host.current_tab() || !host.can_change_tab_set() || epoch_presenting(host) || tabs.size() < 2)
        return {};
    auto state = std::make_shared<Snapshot>();
    state->input = request(host, tabs, true);
    state->plan = decide("split:selection"sv, state->input);
    auto positions = state->plan.get_array("picked"sv);
    if (!positions.has_value() || positions->size() != static_cast<size_t>(tabs.size()))
        return {};
    state->window = &host;
    state->original.reserve(host.tab_count());
    for (int i = 0; i < host.tab_count(); ++i)
        state->original.append(host.tab_at(i));
    state->picked = state->members("picked"sv);
    for (auto const& tab : state->picked)
        state->addresses.append(tab->epoch_snapshot_url());
    return state;
}

bool Snapshot::current() const
{
    if (!window || !window->current_tab() || !window->can_change_tab_set() || epoch_presenting(*window) || window->tab_count() != original.size())
        return false;
    for (int i = 0; i < window->tab_count(); ++i)
        if (!original[i] || window->tab_at(i) != original[i])
            return false;
    for (qsizetype i = 0; i < picked.size(); ++i)
        if (!picked[i] || picked[i]->epoch_snapshot_url() != addresses[i])
            return false;
    return input.serialized() == request(*window, picked, true).serialized();
}

void Snapshot::warn() const
{
    if (window && window->current_tab())
        show_epoch_notice(window->view(), "The tabs changed. Select them again.");
}

Tabs Snapshot::members(StringView key) const
{
    auto rows = plan.get_array(key);
    Tabs result;
    if (rows.has_value()) {
        for (auto const& value : rows->values())
            result.append(original.at(value.as_integer<int>()));
    }
    return result;
}

bool Snapshot::contains(Tab* tab) const
{
    return picked.contains(tab);
}

}
