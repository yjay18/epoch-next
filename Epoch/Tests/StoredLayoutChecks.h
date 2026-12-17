/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// Called by the SessionStore suite, using its regular startup and exit fixtures.
static void check_epoch_layout_lifecycle()
{
    auto database = create_session_database();
    SessionWindowId id;
    auto record = R"({"version":1,"splits":[],"groups":[{"name":"Fieldwork","color":0,"slots":[2]}]})"_string;
    EXPECT(!SessionStore::create()->epoch_layouts());
    {
        auto store = MUST(SessionStore::create(*database));
        id = MUST(store->window_opened());
        auto pin = open_tab(*store, id, "https://a.example/"sv);
        (void)open_tab(*store, id, "https://b.example/"sv);
        MUST(store->tab_pinned_changed(pin, true));
        auto* layouts = store->epoch_layouts();
        VERIFY(layouts);
        EXPECT(MUST(layouts->read(id)).is_empty());
        MUST(layouts->write(id, record));
        MUST(layouts->write(id, record));
        EXPECT_EQ(MUST(layouts->read(id)), record);
        // A failed update must leave the previous complete layout intact.
        MUST(database->execute_raw("CREATE TRIGGER RejectLayout BEFORE UPDATE ON EpochSessionLayouts BEGIN SELECT RAISE(ABORT, 'busy'); END;"sv));
        EXPECT(layouts->write(id, "replacement"_string).is_error());
        EXPECT_EQ(MUST(layouts->read(id)), record);
        MUST(database->execute_raw("DROP TRIGGER RejectLayout;"sv));
        auto other = MUST(store->window_opened());
        MUST(layouts->write(other, "unrelated"_string));
        MUST(database->execute_raw(MUST(String::formatted("DELETE FROM Sessions WHERE id = {};", other)).to_byte_string()));
        EXPECT(MUST(layouts->read(other)).is_empty());
        quit_cleanly(*store, { id });
    }
    {
        auto store = MUST(SessionStore::create(*database, SessionLaunchPolicy::Everything));
        auto plan = store->take_launch_plan();
        VERIFY(plan.size() == 1 && plan[0].tabs.size() == 2);
        EXPECT_EQ(plan[0].window_id, id);
        auto* layouts = store->epoch_layouts();
        VERIFY(layouts);
        EXPECT_EQ(MUST(layouts->read(id)), record);
        MUST(layouts->write(id, {}));
        EXPECT(MUST(layouts->read(id)).is_empty());
        MUST(layouts->write(id, record));
        quit_cleanly(*store, { id }, SessionStore::AfterExit::KeepPinnedTabs);
    }
    {
        auto store = MUST(SessionStore::create(*database, SessionLaunchPolicy::PinnedOnly));
        auto plan = store->take_launch_plan();
        VERIFY(plan.size() == 1 && plan[0].tabs.size() == 1);
        EXPECT(plan[0].tabs[0].pinned);
        EXPECT(MUST(store->epoch_layouts()->read(id)).is_empty());
        EXPECT_EQ(select_i64(*database, "SELECT COUNT(*) FROM EpochSessionLayouts;"_string), 0);
    }
    {
        auto migrated_db = create_session_database();
        auto legacy_record = R"({"version":1,"migrated":true,"groups":[],"splits":[]})"_string;
        SessionWindowId legacy_window;
        {
            auto store = MUST(SessionStore::create(*migrated_db));
            legacy_window = MUST(store->window_opened());
            (void)open_tab(*store, legacy_window, "https://a.example/"sv);
            quit_cleanly(*store, { legacy_window });
        }
        MUST(migrated_db->execute_raw("DROP TABLE EpochSessionLayouts;"sv));
        MUST(migrated_db->execute_raw(R"(
            CREATE TABLE DotSessionLayouts (
                window_id INTEGER PRIMARY KEY REFERENCES Sessions(id) ON DELETE CASCADE,
                layout TEXT NOT NULL
            );
        )"sv));
        MUST(migrated_db->execute_raw(MUST(String::formatted("INSERT INTO DotSessionLayouts(window_id, layout) VALUES ({}, '{}');", legacy_window, legacy_record)).to_byte_string()));
        {
            auto store = MUST(SessionStore::create(*migrated_db, SessionLaunchPolicy::Everything));
            (void)store->take_launch_plan();
            EXPECT_EQ(select_i64(*migrated_db, "SELECT COUNT(*) FROM sqlite_master WHERE type = 'table' AND name = 'DotSessionLayouts';"_string), 0);
            EXPECT_EQ(MUST(store->epoch_layouts()->read(legacy_window)), legacy_record);
        }
    }
}
