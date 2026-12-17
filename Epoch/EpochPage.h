/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/HashTable.h>
#include <Epoch/Looks.h>

class QMenu;

namespace WebView { class HistoryStore; }

namespace Ladybird {
class BookmarkStore;

// Generic native page that forwards page messages with JSON data to Epoch Next's Rust core, returns replies,
// and receives pushed Rust events for every open Epoch Next page.
class EpochPage final : public ThemedPage {
public:
    explicit EpochPage(u64 web_ui_id, bool allow_notes, WebView::IsPrivate, bool allow_import = false, bool allow_draw = false);
    virtual ~EpochPage() override;

    virtual void received_epoch_message(String const& name, JsonValue const& data) override;

    JsonObject import_step(StringView, JsonObject, bool temporary, bool activated, BookmarkStore&, WebView::HistoryStore&);

private:
    WebView::IsPrivate m_is_private;
    bool m_allow_notes;
    bool m_allow_import;
    bool m_allow_draw;
    size_t m_imported_bookmarks { 0 };
    JsonArray m_root_bookmarks;
    HashMap<String, JsonArray> m_bookmark_folders;
    HashTable<String> m_pending_bookmark_ids;
    bool m_bookmark_save_failed { false };
    size_t m_imported_history { 0 };
    void handle_import(StringView, JsonObject const&);
    u64 m_sender_token { 0 };
};

void register_epoch_pages(WebUIPages&);
void adjust_epoch_help_menu(QMenu&);

}
