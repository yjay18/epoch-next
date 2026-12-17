/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/HistoryStorage.h>
#include <LibWebView/URL.h>

namespace WebView {

ErrorOr<size_t> HistoryStore::import_visits(ReadonlySpan<ImportedVisit> rows)
{
    if (m_is_disabled || rows.is_empty())
        return 0;
    return m_storage->import_visits(rows);
}

ErrorOr<size_t> HistoryStore::TransientStorage::import_visits(ReadonlySpan<ImportedVisit> rows)
{
    size_t inserted = 0;
    for (auto const& row : rows) {
        auto url = normalize_url_for_history(row.url);
        if (!url.has_value() || entry_for_url(*url).has_value())
            continue;
        record_visit(*url, row.title, row.visited_at, HistoryVisitTransition::Link, row.count);
        ++inserted;
    }
    return inserted;
}

ErrorOr<size_t> HistoryStore::PersistedStorage::import_visits(ReadonlySpan<ImportedVisit> rows)
{
    size_t inserted = 0;
    TRY(m_database->transaction([&]() -> ErrorOr<void> {
        for (auto const& row : rows) {
            auto url = normalize_url_for_history(row.url);
            if (!url.has_value())
                continue;
            auto entry = entry_after_visit({}, *url, row.title, row.visited_at, HistoryVisitTransition::Link);
            TRY(m_database->try_execute_statement(
                m_statements.import_entry,
                [&](auto) -> ErrorOr<void> {
                    ++inserted;
                    return {};
                },
                *url, row.title.value_or(String {}), max<i64>(1, row.count), entry.last_visited_time,
                entry.direct_visit_count, entry.last_qualifying_visit_time, entry.last_direct_visit_time,
                entry.decayed_visit_score, entry.decayed_direct_score, entry.score_updated_at));
        }
        return {};
    }));
    return inserted;
}

Vector<HistoryStore::RecentPage> HistoryStore::recent_pages(size_t limit)
{
    if (m_is_disabled || limit == 0)
        return {};
    return m_storage->recent_pages(min(limit, static_cast<size_t>(1500)));
}

Vector<HistoryStore::RecentPage> HistoryStore::TransientStorage::recent_pages(size_t limit)
{
    Vector<HistoryEntry const*> candidates;
    for (auto const& entry : m_entries) {
        if (entry.value.url.bytes().size() <= 4096)
            candidates.append(&entry.value);
    }
    sort_entries_for_history_page(candidates);
    Vector<RecentPage> pages;
    for (size_t i = 0; i < min(candidates.size(), limit); ++i) {
        auto& row = *candidates[i];
        pages.append(RecentPage { row.url, row.title.value_or(String {}), row.last_visited_time });
    }
    return pages;
}

Vector<HistoryStore::RecentPage> HistoryStore::PersistedStorage::recent_pages(size_t limit)
{
    Vector<RecentPage> pages;
    pages.ensure_capacity(limit);
    m_database->execute_statement(
        m_statements.recent_pages,
        [&](auto statement_id) -> ErrorOr<void> {
            pages.append(RecentPage {
                m_database->result_column<String>(statement_id, 0),
                m_database->result_column<String>(statement_id, 1),
                m_database->result_column<UnixDateTime>(statement_id, 2),
            });
            return {};
        },
        static_cast<i64>(limit));
    return pages;
}

}
