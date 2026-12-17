/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibDatabase/Database.h>
#include <LibWebView/HistoryStore.h>

namespace WebView {

// Internal to LibWebView. Imports and the compact recent-pages query use
// exactly the same scoring and ordering as ordinary visits and History.
HistoryEntry entry_after_visit(Optional<HistoryEntry> existing_entry, String const& url, Optional<String> const& title, UnixDateTime visited_at, HistoryVisitTransition transition);
void sort_entries_for_history_page(Vector<HistoryEntry const*>& matches);

}

namespace Epoch {

inline ErrorOr<void> prepare_history(Database::Database& database, auto& statements)
{
    statements.import_entry = TRY(database.prepare_statement(R"#(
        INSERT INTO History (
            url, title, visit_count, last_visited_time, direct_visit_count, last_qualifying_visit_time,
            last_direct_visit_time, decayed_visit_score, decayed_direct_score, score_updated_at
        ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
        ON CONFLICT(url) DO NOTHING RETURNING 1;
    )#"sv));
    statements.recent_pages = TRY(database.prepare_statement(R"#(
        SELECT url, substr(title, 1, 400), last_visited_time FROM History
        WHERE length(CAST(url AS BLOB)) <= 4096
        ORDER BY last_visited_time DESC LIMIT ?;
    )#"sv));
    return {};
}

}
