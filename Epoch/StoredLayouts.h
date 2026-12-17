/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibDatabase/Database.h>

namespace Epoch {

// A companion to Ladybird's Sessions table, using the same connection,
// foreign keys and cleanup. No independent history or profile directory.
struct StoredLayouts {
    static ErrorOr<StoredLayouts> prepare(Database::Database&);

    ErrorOr<String> read(i64 window) const;
    ErrorOr<void> write(i64 window, String const& record);
    ErrorOr<void> clear();

    Database::Database* db;
    Database::StatementID select;
    Database::StatementID save;
    Database::StatementID remove;
};

}
