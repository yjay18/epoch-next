/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/ClosedTabs.h>
#include <LibDatabase/ResultRow.h>

namespace Ladybird {

static Error changed()
{
    return Error::from_string_literal("The session changed during a tab action");
}

// Reuse the ordinary closed-tab stack. One review consumes one position,
// independent of tab count. The UI closes its views only after this commits.
ErrorOr<void> EpochClosedTabs::close(SessionStore& store, SessionWindowId id, Vector<SessionTabId> const& strip, Vector<SessionTabId> const& selected, String const& record)
{
    auto& mirror = store.m_transient_storage;
    auto* window = mirror.find_window(id);
    if (!window || window->tabs != strip || selected.size() < 2 || selected.size() >= strip.size()
        || store.m_quitting || store.window_has_pending_tab_closes(id) || store.m_pending_clear_closed_units.has_value())
        return changed();

    TRY(store.drain_window_metadata());
    auto metadata = store.window_metadata_write(id, *window);
    auto closed = UnixDateTime::from_milliseconds_since_epoch(UnixDateTime::now().milliseconds_since_epoch());
    auto unit_id = TRY(store.m_session_id_allocator.allocate());
    auto sequence = TRY(store.m_close_sequence_allocator.allocate());
    auto kind = SessionStore::UnitKind::ClosedTab;
    auto limit = SessionStore::max_closed_units(kind);
    SessionStore::ClosedUnit unit {
        .session_id = unit_id,
        .kind = kind,
        .closed_time = closed,
        .close_sequence = sequence,
        .active_tab_index = 0,
        .source_window_id = id,
        .source_tab_index = {},
        .origin = ClosedSessionUnit::Origin::CloseAction,
        .tabs = {},
        .geometry = {},
        .epoch_batch = store.is_persistent() ? String {} : record,
    };
    Vector<SessionStore::TabWrite> members;
    Vector<SessionTabId> omitted;
    Vector<SessionTabId> kept;
    size_t cursor = 0;
    for (size_t i = 0; i < strip.size(); ++i) {
        auto key = strip[i];
        if (cursor >= selected.size() || selected[cursor] != key) {
            kept.append(key);
            continue;
        }
        ++cursor;
        auto* tab = mirror.find_tab(key);
        if (!tab || tab->pinned || tab->window_id != id || window->active_tab == key)
            return changed();
        if (!SessionStore::is_tab_worth_keeping(tab->url)) {
            omitted.append(key);
            continue;
        }
        if (!unit.source_tab_index.has_value())
            unit.source_tab_index = static_cast<i64>(i);
        auto write = store.tab_write_for(key, *tab, static_cast<i64>(members.size()));
        unit.tabs.append({
            .active_url = tab->url,
            .tab_id = key,
            .current_used_step_index = static_cast<size_t>(write.current_used_step_index),
            .history = store.is_persistent() ? Optional<WebView::SessionHistorySnapshot> {} : tab->history,
            .pinned = false,
        });
        members.append(move(write));
    }
    auto active = kept.find_first_index(window->active_tab);
    if (!active.has_value() || cursor != selected.size() || metadata.tabs_in_order != strip)
        return changed();
    metadata.tabs_in_order = move(kept);
    metadata.active_tab_index = static_cast<i64>(*active);

    if (store.is_persistent()) {
        auto& disk = *store.m_persisted_storage;
        TRY(disk.database->transaction([&]() -> ErrorOr<void> {
            for (auto key : omitted)
                TRY(disk.delete_tab_rows(key));
            if (!members.is_empty()) {
                TRY(disk.insert_closed_unit_row({
                    .id = unit_id,
                    .kind = kind,
                    .closed_at = closed,
                    .close_sequence = sequence,
                    .source_window_id = id,
                    .source_tab_index = unit.source_tab_index,
                    .origin = unit.origin,
                }));
                for (auto const& member : members) {
                    TRY(disk.apply_tab_row_write(member));
                    TRY(disk.database->try_execute_bound_statement(disk.statements.update_tab_parent, [&](auto& bind) -> ErrorOr<void> {
                        TRY(bind("session_id"sv, unit_id));
                        TRY(bind("tab_ordinal"sv, member.tab_ordinal));
                        return bind("id"sv, member.id);
                    }));
                }
                if (auto* layouts = store.epoch_layouts(); layouts && members.size() > 1)
                    TRY(layouts->write(unit_id, record));
                TRY(disk.prune_closed_units(kind, limit));
            }
            return disk.apply_window_metadata(metadata);
        }));
    }

    for (auto key : selected)
        mirror.remove_tab(key);
    if (store.is_persistent())
        mirror.mark_window_metadata_clean(id);
    if (!unit.tabs.is_empty()) {
        mirror.append_closed_unit(move(unit));
        mirror.prune_closed_units(kind, limit);
    }
    return {};
}

Optional<EpochClosedTabs::Batch> EpochClosedTabs::preview(SessionStore& store, Optional<SessionWindowId> requested)
{
    // Do not touch the database for ordinary one-tab reopens. In particular
    // this check must not consume anything if a later commit could fail.
    for (auto const& entry : store.m_transient_storage.closed_units().in_reverse()) {
        if (requested.has_value() && entry.session_id != *requested)
            continue;
        if (entry.kind != SessionStore::UnitKind::ClosedTab || entry.tabs.size() < 2)
            return {};
        Batch result { entry.session_id, entry.source_window_id, {}, entry.epoch_batch };
        if (auto* layouts = store.epoch_layouts()) {
            auto record = layouts->read(entry.session_id);
            if (!record.is_error())
                result.record = record.release_value();
        }
        for (auto const& tab : entry.tabs)
            result.tabs.append({ .tab_id = tab.tab_id, .url = tab.active_url, .pinned = tab.pinned });
        return result;
    }
    return {};
}

// Move existing rows back into their owner in a single transaction. History
// stays in Ladybird's tables until ensure_loaded() selects a particular tab.
// This avoids reading all snapshots and compacting the unit once per member.
ErrorOr<void> EpochClosedTabs::adopt(SessionStore& store, SessionWindowId id, Vector<SessionTabId> const& strip, Batch const& batch, Vector<int> const& positions, String const& record)
{
    auto& mirror = store.m_transient_storage;
    auto* window = mirror.find_window(id);
    if (!window || window->tabs != strip || batch.tabs.size() != positions.size() || positions.size() < 2
        || store.m_quitting || store.window_has_pending_tab_closes(id) || store.m_pending_clear_closed_units.has_value())
        return changed();

    TRY(store.drain_window_metadata());
    auto unit = mirror.closed_units().first_matching([&](auto const& u){return u.session_id == batch.unit;});
    if (!unit.has_value() || unit->kind != SessionStore::UnitKind::ClosedTab || unit->tabs.size() != positions.size())
        return changed();
    auto metadata = store.window_metadata_write(id, *window);
    if (metadata.tabs_in_order != strip)
        return changed();
    auto previous = -1;
    for (size_t i = 0; i < positions.size(); ++i) {
        auto at = positions[i];
        auto const& tab = unit->tabs[i];
        if (at <= previous || static_cast<size_t>(at) > metadata.tabs_in_order.size() || static_cast<size_t>(at) < metadata.pinned_tabs.size() || tab.pinned
            || tab.tab_id != batch.tabs[i].tab_id || tab.active_url != batch.tabs[i].url || mirror.find_tab(tab.tab_id))
            return changed();
        previous = at;
        metadata.tabs_in_order.insert(static_cast<size_t>(at), tab.tab_id);
    }
    metadata.active_tab_index = positions.first();
    if (store.is_persistent()) {
        auto& disk = *store.m_persisted_storage;
        TRY(disk.database->transaction([&]() -> ErrorOr<void> {
            TRY(disk.apply_window_metadata(metadata));
            if (auto* layouts = store.epoch_layouts())
                TRY(layouts->write(id, record));
            return disk.delete_session_rows(batch.unit);
        }));
    }

    auto taken = mirror.take_closed_unit(batch.unit).release_value();
    for (size_t i = 0; i < positions.size(); ++i) {
        auto& tab = taken.tabs[i];
        auto key = tab.tab_id;
        (void)mirror.open_tab(id, key, {
            .window_id = id,
            .url = move(tab.active_url),
            .current_used_step_index = tab.current_used_step_index,
            .history = move(tab.history),
        }, static_cast<size_t>(positions[i]));
    }
    mirror.set_active_tab(batch.tabs.first().tab_id);
    if (store.is_persistent())
        mirror.mark_window_metadata_clean(id);
    return {};
}

// An intact closed window already owns a complete, ordered set of rows.
// Reopen that one session in place, just as launch recovery does. This
// avoids deserializing history for all of its background tabs or making
// the session database compact the old window once per tab.
ErrorOr<Optional<RestoredSessionWindow>> EpochClosedTabs::revive(SessionStore& store, Optional<SessionWindowId> requested)
{
    auto& mirror = store.m_transient_storage;
    if (!store.is_persistent() || !mirror.has_closed_units() || store.m_quitting || store.m_pending_clear_closed_units.has_value())
        return Optional<RestoredSessionWindow> {};
    auto id = requested.value_or(mirror.closed_units().last().session_id);
    auto unit = mirror.closed_units().first_matching([&](auto const& u) { return u.session_id == id; });
    if (!unit.has_value() || unit->kind != SessionStore::UnitKind::ClosedWindow || unit->tabs.size() < 2 || mirror.find_window(id))
        return Optional<RestoredSessionWindow> {};
    auto active = unit->active_tab_index;
    if (active < 0 || static_cast<size_t>(active) >= unit->tabs.size())
        return Optional<RestoredSessionWindow> {};
    bool unpinned = false;
    for (auto const& tab : unit->tabs) {
        if ((tab.pinned && unpinned) || mirror.find_tab(tab.tab_id))
            return Optional<RestoredSessionWindow> {};
        unpinned |= !tab.pinned;
    }

    auto& disk = *store.m_persisted_storage;
    auto activation = TRY(store.m_activation_sequence_allocator.allocate());
    bool needs_repair = false;
    auto result = disk.database->transaction([&]() -> ErrorOr<void> {
        // Check the durable order and tab identity before promoting the row.
        // A rollback also rolls back cleanup of any malformed member.
        auto saved = TRY(disk.read_recovered_tabs(id));
        if (saved.size() != unit->tabs.size()) {
            needs_repair = true;
            return changed();
        }
        for (size_t i = 0; i < saved.size(); ++i) {
            if (saved[i].id != unit->tabs[i].tab_id || saved[i].ordinal != static_cast<i64>(i) || saved[i].pinned != unit->tabs[i].pinned) {
                needs_repair = true;
                return changed();
            }
        }
        TRY(disk.reopen_session(id));
        TRY(disk.database->try_execute_bound_statement(disk.statements.clear_session_restore_at_launch, [&](auto& bind) { return bind("id"sv, id); }));
        return disk.write_session_metadata(id, active, activation);
    });
    // Let Ladybird salvage valid individual tabs from a damaged unit.
    // A real write failure instead retains the complete window for retry.
    if (needs_repair)
        return Optional<RestoredSessionWindow> {};
    TRY(move(result));

    auto restored = mirror.take_closed_unit(id).release_value();
    RestoredSessionWindow window { .window_id = id, .tabs = {}, .active_tab_index = active, .geometry = restored.geometry };
    mirror.open_window(id);
    for (auto& tab : restored.tabs) {
        window.tabs.append({ .tab_id = tab.tab_id, .url = tab.active_url, .pinned = tab.pinned });
        (void)mirror.open_tab(id, tab.tab_id, {
            .window_id = id,
            .url = move(tab.active_url),
            .current_used_step_index = tab.current_used_step_index,
            .history = {},
            .dirty = false,
            .pinned = tab.pinned,
        });
    }
    mirror.set_active_tab(window.tabs[static_cast<size_t>(active)].tab_id);
    mirror.set_activation_sequence(id, activation);
    if (window.geometry.has_value())
        mirror.set_geometry(id, *window.geometry);
    mirror.mark_window_metadata_clean(id);
    return Optional<RestoredSessionWindow> { move(window) };
}

}
