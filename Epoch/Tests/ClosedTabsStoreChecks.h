/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/ClosedTabs.h>

static void check_closed_batch_persistence()
{
    auto database = create_session_database();
    SessionWindowId window;
    SessionWindowId closed;
    Vector<SessionTabId> strip;
    Vector<SessionTabId> selected;
    auto record = R"({"version":1,"order":[1,2,3,4],"groups":[],"splits":[]})"_string;
    {
        auto store = MUST(SessionStore::create(*database));
        window = MUST(store->window_opened());
        for (auto url : { "https://pin.example/"sv, "https://field.example/"sv, "https://keep.example/"sv, "https://field.example/"sv })
            strip.append(open_tab(*store, window, url));
        MUST(store->tab_pinned_changed(strip[0], true));
        store->active_tab_changed(strip[2]);
        selected = { strip[1], strip[3] };
        store->update_tab_state({ .tab_id = strip[1], .history = make_snapshot({ "https://first.example/"sv, "https://field.example/"sv }), .url = parse_url("https://field.example/"sv) });
        store->flush_dirty_state();
        store->update_tab_state({ .tab_id = strip[3], .history = make_snapshot({ "https://second.example/"sv, "https://third.example/"sv, "https://field.example/"sv }), .url = parse_url("https://field.example/"sv) });
        EXPECT(EpochClosedTabs::close(*store, window, strip, { strip[0], strip[3] }, record).is_error());
        EXPECT(EpochClosedTabs::close(*store, window, strip, { strip[2], strip[3] }, record).is_error());
        EXPECT(EpochClosedTabs::close(*store, window, strip, { strip[3], strip[1] }, record).is_error());
        MUST(database->execute_raw("CREATE TRIGGER RejectBatch BEFORE INSERT ON EpochSessionLayouts BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
        EXPECT(EpochClosedTabs::close(*store, window, strip, selected, record).is_error());
        EXPECT(!store->has_closed_units());
        EXPECT_EQ(select_tab_column(*database, "session_id"sv, strip[3]), window);
        EXPECT_EQ(count_entry_rows(*database, strip[1]), 2);
        EXPECT_EQ(count_entry_rows(*database, strip[3]), 0);
        EXPECT_EQ(store->load_tab_history(strip[3])->entries.size(), 3u);
        MUST(database->execute_raw("DROP TRIGGER RejectBatch;"sv));
        MUST(EpochClosedTabs::close(*store, window, strip, selected, record));
        auto preview = EpochClosedTabs::preview(*store, {});
        VERIFY(preview.has_value());
        closed = preview->unit;
        EXPECT_EQ(preview->record, record);
        EXPECT_EQ(preview->tabs.size(), 2u);
        EXPECT_EQ(store->recently_closed_units(4).size(), 1u);
        EXPECT(!store->load_tab_history(strip[3]).has_value());
        EXPECT_EQ(count_entry_rows(*database, strip[3]), 3);
        EXPECT_EQ(select_tab_column(*database, "session_id"sv, strip[1]), closed);
        EXPECT_EQ(select_tab_column(*database, "tab_ordinal"sv, strip[2]), 1);
        quit_cleanly(*store, { window });
    }
    {
        auto store = MUST(SessionStore::create(*database, SessionLaunchPolicy::Everything));
        auto plan = store->take_launch_plan();
        VERIFY(plan.size() == 1 && plan.first().tabs.size() == 2);
        auto preview = EpochClosedTabs::preview(*store, closed);
        VERIFY(preview.has_value());
        EXPECT_EQ(preview->record, record);
        EXPECT_EQ(preview->tabs.first().tab_id, strip[1]);
        EXPECT_EQ(preview->tabs.last().tab_id, strip[3]);
        Vector<SessionTabId> survivors { strip[0], strip[2] };
        EXPECT(EpochClosedTabs::adopt(*store, window, survivors, *preview, { 0, 2 }, record).is_error());
        EXPECT(EpochClosedTabs::adopt(*store, window, survivors, *preview, { 1, 4 }, record).is_error());
        MUST(database->execute_raw("CREATE TRIGGER RejectReopen BEFORE DELETE ON Sessions BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
        EXPECT(EpochClosedTabs::adopt(*store, window, survivors, *preview, { 1, 3 }, "new"_string).is_error());
        EXPECT_EQ(select_tab_column(*database, "session_id"sv, strip[1]), closed);
        EXPECT(!store->load_tab_history(strip[1]).has_value());
        EXPECT(MUST(store->epoch_layouts()->read(window)).is_empty());
        EXPECT_EQ(EpochClosedTabs::preview(*store, {})->unit, closed);
        MUST(database->execute_raw("DROP TRIGGER RejectReopen;"sv));
        MUST(EpochClosedTabs::adopt(*store, window, survivors, *preview, { 1, 3 }, "new"_string));
        EXPECT(!store->has_closed_units());
        EXPECT(MUST(store->epoch_layouts()->read(closed)).is_empty());
        EXPECT_EQ(MUST(store->epoch_layouts()->read(window)), "new"_string);
        EXPECT_EQ(store->load_tab_history(strip[1])->entries.size(), 2u);
        EXPECT_EQ(store->load_tab_history(strip[3])->current_used_step_index, 2u);
        for (size_t i = 0; i < strip.size(); ++i) {
            EXPECT_EQ(select_tab_column(*database, "session_id"sv, strip[i]), window);
            EXPECT_EQ(select_tab_column(*database, "tab_ordinal"sv, strip[i]), static_cast<i64>(i));
        }
        EXPECT_EQ(select_tab_column(*database, "pinned"sv, strip[0]), 1);
        store->active_tab_changed(strip[2]);
        MUST(EpochClosedTabs::close(*store, window, strip, selected, record));
        auto again = EpochClosedTabs::preview(*store, {}).release_value();
        MUST(store->remove_entries_accessed_since(UnixDateTime {}));
        EXPECT(!EpochClosedTabs::preview(*store, {}).has_value());
        EXPECT(EpochClosedTabs::adopt(*store, window, survivors, again, { 1, 3 }, record).is_error());
        EXPECT_EQ(count_entry_rows(*database, strip[3]), 0);
        EXPECT(MUST(store->epoch_layouts()->read(again.unit)).is_empty());
    }
}

static void check_closed_batch_transient()
{
    auto store = SessionStore::create();
    auto window = MUST(store->window_opened());
    auto first = open_tab(*store, window, "https://keep.example/"sv);
    store->active_tab_changed(first);
    auto a = open_tab(*store, window, "https://same.example/"sv);
    auto b = open_tab(*store, window, "https://same.example/"sv);
    auto home = open_tab(*store, window, "about:newtab"sv);
    store->update_tab_state({ .tab_id = a, .history = make_snapshot({ "https://first.example/"sv, "https://same.example/"sv }), .url = parse_url("https://same.example/"sv) });
    MUST(EpochClosedTabs::close(*store, window, { first, a, b, home }, { a, b, home }, "transient"_string));
    auto batch = EpochClosedTabs::preview(*store, {}).release_value();
    EXPECT_EQ(batch.tabs.size(), 2u);
    EXPECT_EQ(batch.record, "transient"_string);
    MUST(EpochClosedTabs::adopt(*store, window, { first }, batch, { 1, 2 }, {}));
    EXPECT_EQ(store->load_tab_history(a)->entries.size(), 2u);
    EXPECT(!store->load_tab_history(b).has_value());
    EXPECT(!store->has_closed_units());
}

static void check_whole_window_reopen()
{
    auto database=create_session_database();
    SessionWindowId id;
    Vector<SessionTabId> strip;
    {
        auto store=MUST(SessionStore::create(*database));
        id=MUST(store->window_opened());
        for(int i=0;i<32;++i) {
            auto tab=open_tab(*store,id,"https://same.example/"sv);
            strip.append(tab);
            store->update_tab_state({.tab_id=tab,.history=make_snapshot({"https://first.example/"sv,"https://same.example/"sv}),.url=parse_url("https://same.example/"sv)});
        }
        MUST(store->tab_pinned_changed(strip[0],true));
        MUST(store->window_closing({.window_id=id,.active_tab_index=13,.closed_at=UnixDateTime::now()}));
        MUST(database->execute_raw("CREATE TRIGGER FailReopen BEFORE UPDATE OF kind ON Sessions BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
        EXPECT(EpochClosedTabs::revive(*store,{}).is_error());
        EXPECT(store->has_closed_units());
        EXPECT(!store->load_tab_history(strip[0]).has_value());
        MUST(database->execute_raw("DROP TRIGGER FailReopen;"sv));
        MUST(database->execute_raw("UPDATE SessionTabs SET tab_ordinal = 61 WHERE tab_ordinal = 31;"sv));
        EXPECT(!MUST(EpochClosedTabs::revive(*store, {})).has_value());
        EXPECT(store->has_closed_units());
        MUST(database->execute_raw("UPDATE SessionTabs SET tab_ordinal = 31 WHERE tab_ordinal = 61;"sv));
        // Reopening an intact session must not rewrite a single tab.
        MUST(database->execute_raw("CREATE TRIGGER RejectTabRewrite BEFORE UPDATE ON SessionTabs BEGIN SELECT RAISE(ABORT, 'unexpected rewrite'); END;"sv));
        auto plan=MUST(EpochClosedTabs::revive(*store,{})).release_value();
        VERIFY(plan.tabs.size()==32);
        EXPECT(plan.tabs[0].pinned);
        EXPECT_EQ(plan.tabs[13].tab_id,strip[13]);
        EXPECT_EQ(plan.active_tab_index,13);
        EXPECT(!store->has_closed_units());
        EXPECT_EQ(store->load_tab_history(strip[27])->entries.size(),2u);
        MUST(database->execute_raw("DROP TRIGGER RejectTabRewrite;"sv));
        store->application_quitting();
        MUST(store->window_closing({.window_id=id,.active_tab_index=13,.closed_at=UnixDateTime::now()}));
        store->mark_clean_exit();
    }
    {
        auto store=MUST(SessionStore::create(*database,SessionLaunchPolicy::Everything));
        auto reopened=store->take_launch_plan();
        VERIFY(reopened.size()==1 && reopened[0].tabs.size()==32);
        EXPECT_EQ(reopened[0].active_tab_index,13);
        EXPECT_EQ(reopened[0].window_id,id);
        EXPECT(!store->has_closed_units());
        for(size_t i=0;i<strip.size();++i)
            EXPECT_EQ(reopened[0].tabs[i].tab_id,strip[i]);
    }
}
