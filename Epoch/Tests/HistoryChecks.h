/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

// Keep registration in the original suite so --suite and discovery agree.
static void check_epoch_recent_pages(WebView::HistoryStore& store)
{
    auto recent = store.recent_pages(2);
    VERIFY(recent.size() == 2);
    EXPECT_EQ(recent[0].url, "https://docs.ladybird.dev/"sv);
    EXPECT_EQ(recent[1].title, "Beta page"sv);
    EXPECT_EQ(recent[1].visited_at, UnixDateTime::from_seconds_since_epoch(30));
    EXPECT(store.recent_pages(0).is_empty());
    EXPECT(WebView::HistoryStore::create_disabled()->recent_pages(2).is_empty());
}

static void check_history_batch_preserves_newer_local_visits_and_skips_duplicates()
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    auto persisted = create_persisted_store(*database);
    auto transient = WebView::HistoryStore::create();
    auto disabled = WebView::HistoryStore::create_disabled();
    auto existing = parse_url("https://example.test/one"sv);
    auto fresh = parse_url("https://example.test/two"sv);
    auto at = UnixDateTime::from_milliseconds_since_epoch(123456);
    WebView::HistoryStore::ImportedVisit visits[] {
        { existing, "Imported"_string, at, 120 },
        { fresh, "First"_string, at, 42 },
        { parse_url("https://example.test/two#fragment"sv), "Duplicate"_string, at, 60 },
    };
    EXPECT_EQ(TRY_OR_FAIL(disabled->import_visits(visits)), 0u);
    for (auto* store : { persisted.ptr(), transient.ptr() }) {
        store->record_visit(existing, "Local"_string);
        EXPECT_EQ(TRY_OR_FAIL(store->import_visits(visits)), 1u);
        EXPECT_EQ(TRY_OR_FAIL(store->import_visits(visits)), 0u);
        EXPECT_EQ(store->entry_for_url(existing)->visit_count, 1);
        EXPECT_EQ(store->entry_for_url(existing)->title.value(), "Local"sv);
        auto entry = store->entry_for_url(fresh).value();
        EXPECT_EQ(entry.title.value(), "First"sv);
        EXPECT_EQ(entry.visit_count, 42);
        EXPECT_EQ(entry.last_visited_time, at);
        EXPECT_EQ(entry.last_qualifying_visit_time, at);
        EXPECT_EQ(entry.direct_visit_count, 0);
        EXPECT_EQ(entry.decayed_visit_score, 1.0);
        store->record_visit(fresh, {}, at);
        EXPECT_EQ(store->entry_for_url(fresh)->visit_count, 43);
    }
}

static void check_failed_history_batch_rolls_back_and_can_be_retried()
{
    auto database = TRY_OR_FAIL(Database::Database::create_memory_backed());
    auto store = create_persisted_store(*database);
    auto at = UnixDateTime::from_milliseconds_since_epoch(123456);
    WebView::HistoryStore::ImportedVisit visits[] {
        { parse_url("https://example.test/one"sv), {}, at, 2 },
        { parse_url("https://example.test/two"sv), "Fail"_string, at, 3 },
    };
    TRY_OR_FAIL(database->execute_raw("CREATE TRIGGER reject_row BEFORE INSERT ON History WHEN NEW.title='Fail' BEGIN SELECT RAISE(ABORT,'test failure'); END;"sv));
    EXPECT(store->import_visits(visits).is_error());
    EXPECT(store->list_entries().is_empty());
    TRY_OR_FAIL(database->execute_raw("DROP TRIGGER reject_row;"sv));
    EXPECT_EQ(TRY_OR_FAIL(store->import_visits(visits)), 2u);
}
