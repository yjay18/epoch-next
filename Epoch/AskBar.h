/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWebView/Autocomplete.h>

namespace Ladybird {

class LocationEdit;

// A mode belongs to the whole edit, including a parked tab or a popup.
// Switching modes elsewhere must never turn a partial question into a search.
class AskBar {
public:
    bool available() const { return m_enabled; }
    bool asking() const { return m_asking; }

    void begin(LocationEdit&);
    bool toggle(LocationEdit&);
    bool commit(LocationEdit&, String const&) const;

    static bool is_question(StringView);
    static Vector<WebView::AutocompleteSuggestion> suggestions(String const&, size_t limit);

private:
    bool m_enabled { false };
    bool m_asking { false };
};

}
