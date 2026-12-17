/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/StoredLayouts.h>
#include <LibDatabase/ResultRow.h>

namespace Epoch {

static constexpr size_t MAX_LAYOUT_BYTES = 160 * 1024;

ErrorOr<StoredLayouts> StoredLayouts::prepare(Database::Database& database)
{
    TRY(database.execute_raw(R"(
        CREATE TABLE IF NOT EXISTS EpochSessionLayouts (
            window_id INTEGER PRIMARY KEY REFERENCES Sessions(id) ON DELETE CASCADE,
            layout TEXT NOT NULL
        );
    )"));
    bool has_legacy = false;
    {
        auto check = TRY(database.prepare_statement("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = 'DotSessionLayouts';"sv));
        TRY(database.try_execute_bound_statement(check, [](auto&) -> ErrorOr<void> { return {}; }, [&](Database::ResultRow&) -> ErrorOr<void> {
            has_legacy = true;
            return {};
        }));
    }
    if (has_legacy) {
        TRY(database.execute_raw("INSERT OR IGNORE INTO EpochSessionLayouts(window_id, layout) SELECT window_id, layout FROM DotSessionLayouts;"sv));
        TRY(database.execute_raw("DROP TABLE DotSessionLayouts;"sv));
    }
    return StoredLayouts {
        &database,
        TRY(database.prepare_statement("SELECT layout FROM EpochSessionLayouts WHERE window_id = :id;"sv)),
        TRY(database.prepare_statement(R"(
            INSERT INTO EpochSessionLayouts(window_id, layout) VALUES (:id, :layout)
            ON CONFLICT(window_id) DO UPDATE SET layout = excluded.layout
            WHERE layout <> excluded.layout;
        )"sv)),
        TRY(database.prepare_statement("DELETE FROM EpochSessionLayouts WHERE window_id = :id;"sv))
    };
}

ErrorOr<String> StoredLayouts::read(i64 window) const
{
    String record;
    TRY(db->try_execute_bound_statement(
        select,
        [&](auto& bind) { return bind("id"sv, window); },
        [&](Database::ResultRow& row) -> ErrorOr<void> {
            record = TRY(row.read_text("layout"sv, MAX_LAYOUT_BYTES));
            return {};
        }));
    return record;
}

ErrorOr<void> StoredLayouts::write(i64 window, String const& record)
{
    if (record.byte_count() > MAX_LAYOUT_BYTES)
        return Error::from_string_literal("Oversized Epoch Next session layout");
    if (record.is_empty())
        return db->try_execute_bound_statement(remove, [&](auto& bind) { return bind("id"sv, window); });
    return db->try_execute_bound_statement(save, [&](auto& bind) -> ErrorOr<void> {
        TRY(bind("id"sv, window));
        return bind("layout"sv, record);
    });
}

ErrorOr<void> StoredLayouts::clear()
{
    return db->execute_raw("DELETE FROM EpochSessionLayouts;");
}

}
