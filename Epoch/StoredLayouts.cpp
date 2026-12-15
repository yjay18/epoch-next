/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Epoch/StoredLayouts.h>
#include <LibDatabase/ResultRow.h>

namespace Epoch {

static constexpr size_t MAX_LAYOUT_BYTES = 160 * 1024;

ErrorOr<StoredLayouts> StoredLayouts::prepare(Database::Database& database)
{
    TRY(database.execute_raw(R"(
        CREATE TABLE IF NOT EXISTS DotSessionLayouts (
            window_id INTEGER PRIMARY KEY REFERENCES Sessions(id) ON DELETE CASCADE,
            layout TEXT NOT NULL
        );
    )"));
    return StoredLayouts {
        &database,
        TRY(database.prepare_statement("SELECT layout FROM DotSessionLayouts WHERE window_id = :id;"sv)),
        TRY(database.prepare_statement(R"(
            INSERT INTO DotSessionLayouts(window_id, layout) VALUES (:id, :layout)
            ON CONFLICT(window_id) DO UPDATE SET layout = excluded.layout
            WHERE layout <> excluded.layout;
        )"sv)),
        TRY(database.prepare_statement("DELETE FROM DotSessionLayouts WHERE window_id = :id;"sv))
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
    return db->execute_raw("DELETE FROM DotSessionLayouts;");
}

}
