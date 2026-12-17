/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <UI/Qt/SessionStore.h>

namespace Ladybird {

class BrowserWindow;

// Keep the session transaction separate from the window and its asynchronous
// close prompts. Neither step needs a parallel store of URLs or page history.
class EpochClosedTabs {
public:
    struct Batch {
        SessionWindowId unit;
        Optional<SessionWindowId> source;
        Vector<RestoredSessionTab> tabs;
        String record;
    };

    static ErrorOr<void> close(SessionStore&, SessionWindowId, Vector<SessionTabId> const& strip, Vector<SessionTabId> const& selected, String const& record);
    static Optional<Batch> preview(SessionStore&, Optional<SessionWindowId>);
    static ErrorOr<void> adopt(SessionStore&, SessionWindowId, Vector<SessionTabId> const& strip, Batch const&, Vector<int> const& positions, String const& record);
    static ErrorOr<Optional<RestoredSessionWindow>> revive(SessionStore&, Optional<SessionWindowId>);
    using Present = Function<void(BrowserWindow&, Optional<SessionWindowGeometry> const&)>;
    static bool reopen(SessionStore&, Optional<SessionWindowId>, BrowserWindow*, bool new_window, Present);
};

}
