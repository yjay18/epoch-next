/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/ChatDock.h>
#include <Epoch/ChatPage.h>
#include <Epoch/NotesDock.h>
#include <Epoch/Compare.h>
#include <Epoch/Files.h>
#include <Epoch/Research.h>
#include <Epoch/DashboardBridge.h>
#include <Epoch/BrowserCards.h>
#include <Epoch/Watch/Watch.h>
#include <Epoch/Epoch.h>
#include <Epoch/EpochPage.h>
#include <Epoch/Keychain.h>
#include <Epoch/LooksBridge.h>
#include <Epoch/PasswordsPage.h>
#include <Epoch/Spaces.h>
#include <Epoch/TabSleep.h>
#include <Epoch/SpeechBridge.h>
#include <Epoch/Tour.h>
#include <Epoch/Temporary.h>
#include <Epoch/Visualizer.h>
#include <LibURL/Parser.h>
#include <LibWebView/HistoryStore.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/Application.h>

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMenu>
#include <QImage>

namespace Ladybird {

static EpochPage* s_import_owner;

static void sync_epoch_new_tab_page_url()
{
    auto& settings = Application::settings();
    if (auto next = Epoch::synced_new_tab_url(settings.new_tab_page_url().serialize()); next.has_value()) {
        if (auto parsed = URL::Parser::basic_parse(*next); parsed.has_value())
            settings.set_new_tab_page_url(parsed.release_value());
    }
}

static bool is_settings_update_message(StringView name, JsonValue const& data)
{
    if (name == "setEpochSettings"sv)
        return true;
    if (name == "epoch:call"sv && data.is_object())
        return data.as_object().get_string("method"sv) == "setEpochSettings"sv;
    return false;
}

EpochPage::EpochPage(u64 web_ui_id, bool allow_notes, WebView::IsPrivate is_private, bool allow_import, bool allow_draw)
    : ThemedPage(web_ui_id, is_private)
    , m_is_private(is_private)
    , m_allow_notes(allow_notes && is_private == WebView::IsPrivate::No)
    , m_allow_import(allow_import && is_private == WebView::IsPrivate::No)
    , m_allow_draw(allow_draw && is_private == WebView::IsPrivate::No)
    , m_sender_token(Epoch::register_page_sender([this](String const& name, JsonValue const& data) {
        auto event = data.is_object() ? data.as_object().get_string("event"sv).value_or(name) : name;
        if (event.bytes_as_string_view().starts_with("lab:"sv) || event.bytes_as_string_view().starts_with("looks:"sv) || event.bytes_as_string_view().starts_with("reading:"sv) || (event != "chat:enabled"sv && event.bytes_as_string_view().starts_with("chat:"sv)) || event.bytes_as_string_view().starts_with("spaces:"sv) || event.bytes_as_string_view().starts_with("dashboard:"sv) || event.bytes_as_string_view().starts_with("visualizer:"sv) || event.bytes_as_string_view().starts_with("research:"sv) || event.bytes_as_string_view().starts_with("restyle:"sv) || event.bytes_as_string_view().starts_with("passwords:"sv))
            return;
        if (m_allow_notes || (!event.bytes_as_string_view().starts_with("docs:"sv) && !event.bytes_as_string_view().starts_with("draw:"sv) && event != "chat:enabled"sv))
            send_message(name, data);
    }))
{
}

EpochPage::~EpochPage()
{
    if (s_import_owner == this) {
        (void)Epoch::answer("import:abandon"sv);
        s_import_owner = nullptr;
    }
    if (m_allow_notes) {
        JsonObject payload;
        payload.set("_owner"sv, web_ui_id());
        (void)Epoch::answer("docs:unlockOwner"sv, JsonValue { move(payload) });
    }
    Epoch::unregister_page_sender(m_sender_token);
}

static bool is_hex_16(StringView value)
{
    return value.length() == 16 && all_of(value, [](char ch) {
        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
    });
}

static bool is_element_fragment(StringView value)
{
    return !value.is_empty() && value.length() <= 64 && all_of(value, [](char ch) {
        return is_ascii_alphanumeric(ch) || ch == '_' || ch == '-';
    });
}

static Optional<URL::URL> docs_target_url(StringView method, JsonObject const& request)
{
    auto payload = request.get_object("data"sv);
    if (method == "docs:open"sv) {
        auto id = payload.has_value() ? payload->get_string("id"sv) : Optional<String> {};
        if (!id.has_value() || id->is_empty())
            return URL::URL::about("notes"sv);
        if (is_hex_16(*id))
            return URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", *id)));
        return {};
    }
    if (method != "docs:link"sv)
        return {};
    auto raw = payload.has_value() ? payload->get_string("url"sv) : Optional<String> {};
    if (!raw.has_value() || raw->bytes().size() > 4096)
        return {};
    auto view = raw->bytes_as_string_view();
    for (auto prefix : { "epoch://docs/"sv, "dot://docs/"sv }) {
        if (view.starts_with(prefix)) {
            auto id = view.substring_view(prefix.length());
            return is_hex_16(id) ? URL::Parser::basic_parse(MUST(String::formatted("about:notes?id={}", id))) : Optional<URL::URL> {};
        }
    }
    for (auto prefix : { "epoch://draw/"sv, "dot://draw/"sv }) {
        if (view.starts_with(prefix)) {
            auto rest = view.substring_view(prefix.length());
            auto hash = rest.find('#');
            auto id = hash.has_value() ? rest.substring_view(0, *hash) : rest;
            if (!is_hex_16(id))
                return {};
            if (hash.has_value()) {
                auto fragment = rest.substring_view(*hash + 1);
                return is_element_fragment(fragment) ? URL::Parser::basic_parse(MUST(String::formatted("about:draw?id={}#{}", id, fragment))) : Optional<URL::URL> {};
            }
            return URL::Parser::basic_parse(MUST(String::formatted("about:draw?id={}", id)));
        }
    }
    auto url = URL::Parser::basic_parse(view);
    if (!url.has_value() || url->includes_credentials() || !url->scheme().is_one_of("http"sv, "https"sv)
        || !url->host().has_value() || url->serialized_host().is_empty())
        return {};
    return url;
}

static Optional<URL::URL> import_url(JsonObject const& row)
{
    auto address = row.get_string("url"sv);
    if (!address.has_value())
        return {};
    auto url = URL::Parser::basic_parse(*address);
    if (!url.has_value() || (url->scheme() != "http"sv && url->scheme() != "https"sv) || url->includes_credentials())
        return {};
    return url;
}

static void collect_bookmark_ids(Vector<BookmarkItem> const& items, HashTable<String>& ids)
{
    for (auto const& item : items) {
        ids.set(item.id);
        if (item.is_folder())
            collect_bookmark_ids(item.folder().children, ids);
    }
}

JsonObject EpochPage::import_step(StringView method, JsonObject payload, bool temporary, bool activated, BookmarkStore& bookmarks, WebView::HistoryStore& history)
{
    JsonObject result;
    if (!m_allow_import) {
        result.set("state"sv, "error"_string);
        result.set("message"sv, "Import is available in regular Epoch Next settings"_string);
    } else if (s_import_owner && s_import_owner != this) {
        result.set("state"sv, "error"_string);
        result.set("message"sv, "Another settings page is importing"_string);
    } else if (method != "import:find"sv && method != "import:start"sv && method != "import:status"sv) {
        result.set("state"sv, "error"_string);
        result.set("message"sv, "Unknown import action"_string);
    } else if (method == "import:start"sv && !activated) {
        result.set("state"sv, "error"_string);
        result.set("message"sv, "Press Import to start"_string);
    } else {
        payload.set("temporary"sv, temporary);
        auto answer = Epoch::answer(method, JsonValue { move(payload) });
        if (answer.has_value() && answer->is_object())
            result = move(answer->as_object());
        auto state = result.get_string("state"sv);
        if (method == "import:find"sv && state == "working"sv)
            s_import_owner = this;
        if (state == "done"sv || state == "error"sv)
            s_import_owner = nullptr;
        if (method == "import:start"sv && result.get_string("state"sv) == "working"sv) {
            m_root_bookmarks = {};
            m_bookmark_folders.clear();
            m_pending_bookmark_ids.clear();
            m_bookmark_save_failed = false;
            m_imported_bookmarks = 0;
            m_imported_history = 0;
        }
        if (auto rows = result.get_array("bookmarkRows"sv); rows.has_value()) {
            auto& store = bookmarks;
            HashTable<String> ids;
            collect_bookmark_ids(store.root_items(), ids);
            rows->for_each([&](JsonValue const& value) {
                auto const& row = value.as_object();
                auto id = row.get_string("id"sv).value();
                auto seen = [&](String const& candidate) {
                    return ids.contains(candidate) || m_pending_bookmark_ids.contains(candidate);
                };
                bool legacy_seen = false;
                if (id.starts_with_bytes("epoch-electron-"sv)) {
                    auto legacy = MUST(String::formatted("dot-electron-{}", id.bytes_as_string_view().substring_view("epoch-electron-"sv.length())));
                    legacy_seen = seen(legacy);
                }
                if (seen(id) || legacy_seen || !import_url(row).has_value())
                    return;
                m_pending_bookmark_ids.set(id);
                auto folder = row.get_string("folder"sv).value_or(String {});
                auto space = row.get_string("space"sv).value_or(String {});
                if (!space.is_empty() && space != "home"sv)
                    folder = folder.is_empty() ? space : MUST(String::formatted("{} / {}", space, folder));
                if (folder.is_empty())
                    m_root_bookmarks.must_append(value);
                else
                    m_bookmark_folders.ensure(folder).must_append(value);
                ++m_imported_bookmarks;
            });
            if (result.get_bool("lastBookmarks"sv).value_or(false)) {
                for (auto& [title, children] : m_bookmark_folders) {
                    JsonObject folder;
                    folder.set("id"sv, MUST(String::formatted("{}-folder", children.at(0).as_object().get_string("id"sv).value())));
                    folder.set("type"sv, "folder"_string);
                    folder.set("title"sv, title);
                    folder.set("children"sv, move(children));
                    m_root_bookmarks.must_append(move(folder));
                }
                m_bookmark_save_failed = !store.import_items(m_root_bookmarks);
                m_root_bookmarks = {};
                m_bookmark_folders.clear();
                m_pending_bookmark_ids.clear();
            }
            result.remove("bookmarkRows"sv);
        }
        if (auto rows = result.get_array("historyRows"sv); rows.has_value()) {
            Vector<WebView::HistoryStore::ImportedVisit> visits;
            visits.ensure_capacity(rows->size());
            rows->for_each([&](JsonValue const& value) {
                auto const& row = value.as_object();
                auto url = import_url(row);
                if (!url.has_value())
                    return;
                visits.unchecked_append(WebView::HistoryStore::ImportedVisit {
                    .url = url.release_value(),
                    .title = row.get_string("title"sv).map([](auto const& title) { return String { title }; }),
                    .visited_at = UnixDateTime::from_milliseconds_since_epoch(row.get_integer<i64>("last"sv).value()),
                    .count = row.get_integer<i64>("count"sv).value(),
                });
            });
            result.remove("historyRows"sv);
            auto inserted = history.import_visits(visits);
            if (inserted.is_error()) {
                (void)Epoch::answer("import:abandon"sv);
                s_import_owner = nullptr;
                result.set("state"sv, "error"_string);
                result.set("message"sv, "Could not save history. Run the import again."_string);
                return result;
            }
            m_imported_history += inserted.value();
        }
        if (auto counts = result.get_object("result"sv); counts.has_value()) {
            if (m_bookmark_save_failed) {
                JsonObject failure;
                failure.set("state"sv, "error"_string);
                failure.set("message"sv, "Could not save bookmarks. Run the import again."_string);
                return failure;
            }
            counts->set("bookmarks"sv, m_imported_bookmarks);
            counts->set("history"sv, m_imported_history);
            result.set("result"sv, counts.release_value());
        }
    }
    return result;
}

void EpochPage::handle_import(StringView method, JsonObject const& request)
{
    auto activated = m_allow_import && method == "import:start"sv && consume_user_activation();
    auto result = import_step(method, request.get_object("data"sv).value_or(JsonObject {}),
        Application::the().profile_is_temporary(), activated, Application::bookmark_store(), Application::history_store());
    if (result.has("result"sv)) {
        if (auto settings = Epoch::answer("loadEpochSettings"sv, {}); settings.has_value())
            Epoch::broadcast_event("epoch:settings-changed"sv, *settings);
        sync_epoch_new_tab_page_url();
    }
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, true);
    reply.set("result"sv, move(result));
    send_message("epoch:reply"_string, JsonValue { move(reply) });
}

void EpochPage::received_epoch_message(String const& name, JsonValue const& data)
{
    auto method = name == "epoch:call"sv && data.is_object()
        ? data.as_object().get_string("method"sv).value_or(String {})
        : name;
    if (method.bytes_as_string_view().starts_with("link:"sv)) {
        if (name != "epoch:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        // Only regular-window Epoch Next settings may call these, and turning on needs a click.
        Epoch::LinkCaller caller {
            .settings_page = m_allow_import,
            .activated = m_allow_import && method == "link:enable"sv && consume_user_activation(),
            .temporary = Application::the().profile_is_temporary(),
        };
        JsonObject reply;
        reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, true);
        reply.set("result"sv, Epoch::link_page_call(method, request.get_object("data"sv).value_or(JsonObject {}), caller, Epoch::Keychain::read_other));
        send_message("epoch:reply"_string, JsonValue { move(reply) });
        return;
    }
    if (method.bytes_as_string_view().starts_with("import:"sv)) {
        if (name == "epoch:call"sv && data.is_object())
            handle_import(method, data.as_object());
        return;
    }
    if (m_is_private == WebView::IsPrivate::Yes && Epoch::refuse_private_notes_call(name, data, [this](String const& reply_name, JsonValue const& reply) {
            send_message(reply_name, reply);
        }))
        return;
    bool is_draw = method.bytes_as_string_view().starts_with("draw:"sv);
    bool is_docs = method.bytes_as_string_view().starts_with("docs:"sv);
    if (((is_draw || is_docs) && !m_allow_notes) || method == "docs:copy"sv || method == "draw:copy"sv) {
        if (name != "epoch:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        JsonObject result;
        bool copied = false;
        if (m_allow_notes && name == "epoch:call"sv) {
            if (auto payload = request.get_object("data"sv); payload.has_value()) {
                auto text_key = is_draw ? "data"sv : "markdown"sv;
                if (auto png = payload->get_string(text_key); is_draw && png.has_value() && png->bytes_as_string_view().starts_with("data:image/png;base64,"sv)) {
                    auto bytes = png->bytes_as_string_view().substring_view(22);
                    if (bytes.length() <= 14 * 1024 * 1024) {
                        auto image = QImage::fromData(QByteArray::fromBase64(QByteArray(bytes.characters_without_null_termination(), bytes.length())), "PNG");
                        if (!image.isNull()) {
                            QGuiApplication::clipboard()->setImage(image);
                            copied = true;
                        }
                    }
                } else if (auto markdown = payload->get_string(text_key); markdown.has_value() && markdown->bytes().size() <= 4 * 1024 * 1024) {
                    auto text = markdown->bytes_as_string_view();
                    QGuiApplication::clipboard()->setText(QString::fromUtf8(text.characters_without_null_termination(), text.length()));
                    copied = true;
                }
            }
        }
        result.set("ok"sv, copied);
        if (!copied)
            result.set("message"sv, "Notes storage is unavailable or the clipboard request was invalid"_string);
        JsonObject reply;
        reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        send_message("epoch:reply"_string, JsonValue { move(reply) });
        return;
    }
    if (method == "draw:draft"sv) {
        if (name != "epoch:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        JsonObject result;
        if (!m_allow_draw || Application::the().profile_is_temporary()) {
            result.set("ok"sv, false);
            result.set("message"sv, "Drawings aren’t available here."_string);
        } else if (!consume_user_activation()) {
            result.set("ok"sv, false);
            result.set("message"sv, "Use Undo or Keep on the drawing to continue."_string);
        } else {
            JsonObject clean;
            if (auto payload = request.get_object("data"sv); payload.has_value()) {
                if (auto board_id = payload->get_string("id"sv); board_id.has_value())
                    clean.set("id"sv, *board_id);
                if (auto what = payload->get_string("what"sv); what.has_value())
                    clean.set("what"sv, *what);
            }
            if (auto answer = Epoch::answer("draw:draft"sv, JsonValue { move(clean) }); answer.has_value() && answer->is_object())
                result = move(answer->as_object());
            else {
                result.set("ok"sv, false);
                result.set("message"sv, "Drawing storage is unavailable"_string);
            }
        }
        JsonObject reply;
        reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        send_message("epoch:reply"_string, JsonValue { move(reply) });
        return;
    }
    if (m_allow_notes && method.is_one_of("docs:open"sv, "docs:link"sv)) {
        if (name != "epoch:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        auto target = docs_target_url(method, request);
        bool opened = false;
        bool from_notes_dock = method == "docs:open"sv && notes_dock_window_for_page(web_ui_id());
        if (target.has_value()) {
            auto* window = regular_window_for_epoch_page(web_ui_id());
            if (!window)
                window = notes_dock_window_for_page(web_ui_id());
            if (!window)
                window = Application::the().non_private_window_if_any();
            if (window && window->is_private() == WebView::IsPrivate::No) {
                auto& tab = window->create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
                tab.navigate(*target);
                if (from_notes_dock)
                    finish_close_notes_dock_for_page(web_ui_id(), false);
                opened = true;
            }
        }
        JsonObject result;
        result.set("ok"sv, opened);
        if (!opened)
            result.set("message"sv, "Opening links is unavailable"_string);
        JsonObject reply;
        reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        send_message("epoch:reply"_string, JsonValue { move(reply) });
        return;
    }
    if (m_allow_notes && method.is_one_of("docs:panel-ready-to-close"sv, "docs:panel-stay"sv) && name == "epoch:call"sv && data.is_object()) {
        if (method == "docs:panel-stay"sv)
            keep_notes_dock_for_page(web_ui_id());
        else
            finish_close_notes_dock_for_page(web_ui_id());
        JsonObject result;
        result.set("ok"sv, true);
        JsonObject reply;
        reply.set("id"sv, data.as_object().get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, true);
        reply.set("result"sv, move(result));
        send_message("epoch:reply"_string, JsonValue { move(reply) });
        return;
    }
    if (m_allow_notes && method == "docs:lock"sv && name == "epoch:call"sv && data.is_object()) {
        auto request = data.as_object();
        auto payload = request.get_object("data"sv).value_or(JsonObject {});
        payload.set("_owner"sv, web_ui_id());
        request.set("data"sv, move(payload));
        (void)Epoch::dispatch_page_message(name, JsonValue { move(request) }, [this](String const& reply_name, JsonValue const& reply_data) {
            send_message(reply_name, reply_data);
        });
        return;
    }
    bool replied = Epoch::dispatch_page_message(name, data, [this, &method](String const& reply_name, JsonValue const& reply_data) {
        if (method == "draw:card-sources"sv && reply_data.is_object()) {
            auto reply = reply_data.as_object();
            if (auto result = reply.get_object("result"sv); result.has_value()) {
                JsonArray tabs;
                auto* window = regular_window_for_epoch_page(web_ui_id());
                if (window && window->is_private() == WebView::IsPrivate::No) {
                    for (int i = 0; i < window->tab_count() && tabs.size() < 40; ++i) {
                        auto* tab = window->tab_at(i);
                        auto url = tab->url();
                        if ((url.scheme() != "http"sv && url.scheme() != "https"sv) || url.includes_credentials())
                            continue;
                        auto address = url.serialize();
                        if (address.bytes().size() > 2048)
                            continue;
                        auto title = tab->title().left(200).toUtf8();
                        JsonObject source;
                        source.set("ref"sv, address);
                        source.set("title"sv, String::from_utf8_with_replacement_character({ reinterpret_cast<u8 const*>(title.constData()), static_cast<size_t>(title.size()) }));
                        tabs.must_append(move(source));
                    }
                }
                auto fields = *result;
                fields.set("tabs"sv, move(tabs));
                reply.set("result"sv, move(fields));
                send_message(reply_name, JsonValue { move(reply) });
                return;
            }
        }
        send_message(reply_name, reply_data);
        if (method == "draw:ai-action"sv && reply_data.is_object()) {
            auto result = reply_data.as_object().get_object("result"sv);
            if (result.has_value() && result->get_bool("ok"sv).value_or(false)) {
                if (auto context = result->get_string("context"sv); context.has_value() && !context->is_empty()) {
                    auto* window = regular_window_for_epoch_page(web_ui_id());
                    if (!window)
                        window = Application::the().non_private_window_if_any();
                    if (window && window->is_private() == WebView::IsPrivate::No)
                        open_chat_dock(window->view(), *context);
                }
            }
        }
        if (method == "docs:drawing-open"sv && reply_data.is_object()) {
            auto result = reply_data.as_object().get_object("result"sv);
            if (result.has_value() && result->get_bool("ok"sv).value_or(false)) {
                if (auto id = result->get_string("id"sv); id.has_value()) {
                    auto address = MUST(String::formatted("about:draw?id={}", *id));
                    auto* window = regular_window_for_epoch_page(web_ui_id());
                    if (!window)
                        window = notes_dock_window_for_page(web_ui_id());
                    if (!window)
                        window = Application::the().non_private_window_if_any();
                    if (auto url = URL::Parser::basic_parse(address); window && url.has_value()) {
                        auto& tab = window->create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
                        tab.navigate(*url);
                    }
                }
            }
        }
    }, [&](bool folder) -> Optional<String> {
        if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
            return {};
        QString path;
        if (is_draw) {
            auto payload = data.as_object().get_object("data"sv);
            auto format = payload->get_string("format"sv).value_or(String {});
            auto extension = format == "mermaid"sv ? QStringLiteral("mmd") : QString::fromUtf8(format.bytes_as_string_view().characters_without_null_termination(), format.bytes().size());
            path = QFileDialog::getSaveFileName(nullptr, QStringLiteral("Export drawing"), QStringLiteral("Drawing.") + extension, QStringLiteral("Drawing (*.") + extension + QStringLiteral(")"));
        } else {
            path = folder
            ? QFileDialog::getExistingDirectory(nullptr, QStringLiteral("Export Markdown with images"))
            : QFileDialog::getSaveFileName(nullptr, QStringLiteral("Export Markdown"), QStringLiteral("Note.md"), QStringLiteral("Markdown (*.md)"));
        }
        if (path.isEmpty())
            return {};
        auto utf8 = path.toUtf8();
        return String::from_utf8_with_replacement_character({ reinterpret_cast<u8 const*>(utf8.constData()), static_cast<size_t>(utf8.size()) });
    });
    if (replied && is_settings_update_message(name, data))
        sync_epoch_new_tab_page_url();
}

template<typename Bridge>
class LibraryPage final : public ThemedPage {
public:
    LibraryPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private, IsSame<Bridge, Epoch::LooksBridge>)
        , m_bridge(make_bridge(id, is_private == WebView::IsPrivate::Yes))
    {
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override
    {
        m_bridge.receive(name, data);
    }

private:
    Bridge make_bridge(u64 id, bool is_private)
    {
        auto activate = [this] { return consume_user_activation(); };
        auto send = [this](auto const& name, auto const& data) { send_message(name, data); };
        if constexpr (IsSame<Bridge, Epoch::SpeechBridge>)
            return Bridge(id, is_private, Epoch::system_voice(), move(activate), move(send));
        else if constexpr (IsSame<Bridge, Epoch::LooksBridge>)
            return Bridge(is_private, move(activate), move(send), Epoch::refresh_look);
        else if constexpr (IsSame<Bridge, Epoch::DashboardBridge>)
            return Bridge(is_private, move(activate), move(send), [id](StringView method, JsonObject const& data) {
                if (method == "dashboard:focusSleep"sv) {
                    auto* window = regular_window_for_epoch_page(id);
                    if (!window)
                        return false;
                    show_epoch_sleep_review(*window, false);
                    return true;
                }
                return Watch::command(id, method, data);
            }, BrowserCards::for_page(id, [this](auto const& message, auto const& payload) { send_message(message, payload); }));
        else
            return Bridge(is_private, move(activate), move(send));
    }

    Bridge m_bridge;
};

template<Epoch::Reference Page>
class ReferencePage final : public ThemedPage {
public:
    ReferencePage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , m_private(is_private == WebView::IsPrivate::Yes)
    {
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override
    {
        Epoch::dispatch_reference_message(Page, name, data, m_private, [this](String const& message, JsonValue const& reply) { send_message(message, reply); });
    }

private:
    bool m_private;
};

void register_epoch_pages(WebUIPages& pages)
{
    Epoch::initialize_looks();
    sync_epoch_new_tab_page_url();
    register_chat_page(pages);
    register_files_page(pages);
    register_compare_page(pages);
    register_research_page(pages);
    register_visualizer_page(pages);
    register_spaces_page(pages);
    register_passwords_page(pages);
    register_epoch_temporary_page(pages);
    pages.register_page("tour"_string, "Epoch Next tour"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<ReferencePage<Epoch::Reference::Tour>>(id, is_private);
    });
    pages.register_page("looks"_string, "Looks"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<LibraryPage<Epoch::LooksBridge>>(id, is_private);
    });
    pages.register_page("dashboard"_string, "Dashboard"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<LibraryPage<Epoch::DashboardBridge>>(id, is_private);
    });
    pages.register_page("reading-list"_string, "Reading list"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<LibraryPage<Epoch::SpeechBridge>>(id, is_private);
    });
    for (auto host : { "epoch"_string, "dot"_string }) {
        auto title = host == "epoch"sv ? "Epoch Next field guide"_string : String {};
        pages.register_page(move(host), move(title), [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
            return make<ReferencePage<Epoch::Reference::Guide>>(id, is_private);
        });
    }
    pages.register_page("draw"_string, "Drawing"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<EpochPage>(web_ui_id, true, is_private, false, true);
    });
    pages.register_page("notes"_string, "Notes"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<EpochPage>(web_ui_id, true, is_private);
    });
    for (auto host : { "epoch-settings"_string, "dot-settings"_string }) {
        auto title = host == "epoch-settings"sv ? "Epoch Next"_string : String {};
        pages.register_page(move(host), move(title), [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
            return make<EpochPage>(web_ui_id, false, is_private, true);
        });
    }
}

void adjust_epoch_help_menu(QMenu& help_menu)
{
    if (Epoch::shows_feedback_menu())
        return;

    auto actions = help_menu.actions();
    for (int i = 0; i < actions.size(); ++i) {
        if (actions[i]->text() != QStringLiteral("Send Feedback"))
            continue;
        help_menu.removeAction(actions[i]);
        if (i + 1 < actions.size() && actions[i + 1]->isSeparator())
            help_menu.removeAction(actions[i + 1]);
        break;
    }
}

}
