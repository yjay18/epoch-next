/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Presentation.h>
#include <Epoch/Selection/Plan.h>
#include <Epoch/SessionLayout.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Selection {

void Snapshot::reorder(Tab& clicked, int edge) const
{
    if (!current() || !contains(&clicked))
        return warn();
    auto data = input;
    data.set("slot"sv, window->tab_index(&clicked));
    data.set("drop"sv, edge);
    auto result = decide("split:reorder"sv, AK::move(data));
    auto order = result.get_array("order"sv);
    if (!order.has_value() || order->size() != static_cast<size_t>(original.size()))
        return warn();
    auto deferred = window->tab_widget().defer_tab_updates();
    int index = 0;
    for (auto const& slot : order->values()) {
        auto* tab = original[slot.as_integer<int>()].data();
        if (window->tab_at(index) != tab)
            window->move_tab(window->tab_index(tab), index);
        ++index;
    }
    epoch_layout_changed(*window);
}

void Snapshot::transfer(BrowserWindow* destination, Optional<int> edge) const
{
    if (!current() || window->is_private() == WebView::IsPrivate::Yes)
        return warn();
    if (destination && (destination == window || !destination->current_tab() || !destination->can_change_tab_set() || epoch_presenting(*destination) || destination->is_private() != WebView::IsPrivate::No))
        return warn();
    auto data = input;
    auto existing = destination ? destination->tab_count() : 0;
    if (destination) {
        data.set("destination"sv, strip(*destination, true));
    } else {
        JsonObject empty;
        empty.set("count"sv, 0);
        empty.set("pinned"sv, 0);
        empty.set("private"sv, false);
        data.set("destination"sv, AK::move(empty));
    }
    if (edge.has_value())
        data.set("drop"sv, *edge);
    auto result = decide("split:transfer"sv, AK::move(data));
    auto positions = result.get_array("positions"sv);
    auto pairs = result.get_array("pairs"sv);
    auto groups = result.get_array("groups"sv);
    auto after = result.get_integer<int>("after"sv);
    auto focus = result.get_integer<int>("focus"sv);
    if (!positions.has_value() || positions->size() != static_cast<size_t>(picked.size()) || !pairs.has_value()
        || !groups.has_value() || !after.has_value() || !focus.has_value())
        return show_epoch_notice(window->view(), "Keep a tab in this window and check that the destination has room.");

    // Detach the active renderer first when opening a new window. Every
    // other member can then be inserted without selecting or waking it.
    auto* active = window->current_tab();
    window->activate_tab(*after);
    if (window->current_tab() != original.value(*after) || window->tab_widget().current_index() != *after)
        return warn();
    if (!destination)
        destination = &window->detach_tab_to_new_window(window->tab_index(active),
            window->mapToGlobal(QPoint(window->width() / 4, window->height() / 4)));
    {
        auto source_updates = window->tab_widget().defer_tab_updates();
        auto target_updates = destination->tab_widget().defer_tab_updates();
        for (qsizetype i = 0; i < picked.size(); ++i) {
            auto* tab = picked[i].data();
            if (existing == 0 && tab == active)
                continue;
            auto at = positions->at(i).as_integer<int>();
            window->move_tab_to_window(window->tab_index(tab), *destination, at, Web::HTML::ActivateTab::No);
        }
    }
    if (destination->tab_count() != existing + picked.size() || destination->tab_at(*focus) != active)
        return warn();
    destination->activate_tab(*focus);
    if (!pairs->is_empty()) {
        // Existing pairs have live identities. Only the moved panes need
        // new bindings in this window.
        JsonArray added;
        for (auto const& value : pairs->values()) {
            auto left = value.as_object().get_integer<int>("left"sv).value();
            if (contains(destination->tab_at(left)))
                added.must_append(value);
        }
        JsonArray pages;
        for (int i = 0; i < destination->tab_count(); ++i) {
            JsonObject entry;
            entry.set("url"sv, destination->tab_at(i)->epoch_snapshot_url().serialize());
            pages.must_append(AK::move(entry));
        }
        restore_epoch_splits(*destination, added, pages);
    }
    restore_epoch_groups(*destination, *groups);
    epoch_layout_changed(*window);
    epoch_layout_changed(*destination);
    if (destination->isMinimized())
        destination->showNormal();
    destination->raise();
    destination->activateWindow();
}

}
