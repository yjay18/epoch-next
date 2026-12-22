/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Memory.h>
#include <AK/JsonObject.h>
#include <memory>
#include <Epoch/ChatAgent.h>
#include <Epoch/ChatBridge.h>
#include <Epoch/ChatPage.h>
#include <Epoch/ChatSources.h>
#include <Epoch/Dictation.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>
#include <Epoch/Looks.h>
#include <Epoch/Spaces.h>
#include <Epoch/Voice.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QClipboard>
#include <QFileDialog>
#include <QImage>
#include <QInputDialog>
#include <QLineEdit>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

class ChatPage final : public ThemedPage
    , public Epoch::ChatBridge {
public:
    ChatPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Epoch::ChatBridge(is_private == WebView::IsPrivate::Yes)
    {
        m_agent = make<ChatAgent>(ChatAgent::Host {
            .window = [this]() -> BrowserWindow* { return owner_window(); },
            .action_done = [this](String step, JsonObject result) { tool_action_done(move(step), move(result)); },
            .tab_event = [this](u64 view, String kind, String url, String title) { notify_agent_tab_event(view, move(kind), move(url), move(title)); },
            .pause = [this](StringView reason) { pause_agent(reason); },
            .stop = [this] { cancel(); },
        });
        m_timeout.setSingleShot(true);
        QObject::connect(&m_timeout, &QTimer::timeout, &m_timeout, [this] {
            cancel_request();
            finish(true, {});
        });
        m_voice_silence.setSingleShot(true);
        QObject::connect(&m_voice_silence, &QTimer::timeout, &m_voice_silence, [this] {
            if (m_on_voice_silence)
                m_on_voice_silence();
        });
    }

    virtual ~ChatPage() override
    {
        *m_alive = false;
        ++m_key_edit_generation;
        m_voice_silence.stop();
        m_on_voice_silence = nullptr;
        cancel();
        if (m_agent)
            m_agent->release_all();
        cancel_key_dialog();
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool voice_available() const override { return !is_private() && Epoch::voice_recognition_available(); }
    virtual bool speech_available() const override { return !is_private() && Epoch::voice_speech_available(); }
    virtual OwnPtr<Epoch::SpeechRecogniser> make_recogniser() override { return Epoch::create_speech_recogniser(); }
    virtual OwnPtr<Epoch::Voice> make_voice() override { return Epoch::create_chat_voice(); }
    virtual void start_voice_silence_timer(u32 ms, Function<void()> on_timeout) override
    {
        m_on_voice_silence = move(on_timeout);
        m_voice_silence.start(static_cast<int>(ms));
    }
    virtual void stop_voice_silence_timer() override
    {
        m_voice_silence.stop();
        m_on_voice_silence = nullptr;
    }
    virtual void on_voice_session_starting() override
    {
        // One microphone session at a time: dictation and any other Chat surface stop.
        stop_epoch_dictation();
        Epoch::broadcast_event("chat:voiceStopExternal"sv, JsonObject {});
    }
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& payload) override { send_message(name, payload); }

    virtual bool unlock_memories(StringView, bool, u64) override { return false; }

    virtual void unlock_memories_async(StringView slot, bool create, u64 owner, Function<void(bool)> done) override
    {
        auto slot_str = String::from_utf8(slot);
        if (slot_str.is_error() || Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen") || !Epoch::secret_store_available()) {
            if (done)
                done(false);
            return;
        }
        Epoch::Keychain::unlock_memories_async(slot_str.release_value(), create, owner, move(done));
    }

    virtual void choose_sources(JsonValue id, u64 owner) override
    {
        auto* dialog = m_dialog ? nullptr : create_chat_source_picker(web_ui_id(), owner);
        if (!dialog)
            return reject(id, "Open Chat in the current window to choose sources."_string);
        m_dialog = dialog;
        QObject::connect(dialog, &QDialog::finished, &m_timeout, [this, dialog, id](int status) {
            m_dialog.clear();
            sources_chosen(id, status == QDialog::Accepted ? take_chat_source_preview(*dialog) : JsonObject {});
        });
        dialog->open();
    }

    static Tab* find_tab_by_view(u64 view_id)
    {
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = qobject_cast<BrowserWindow*>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            for (int i = 0; i < window->tab_count(); ++i) {
                auto* tab = window->tab_at(i);
                if (tab->is_loaded() && tab->view().view_id() == view_id)
                    return tab;
            }
        }
        return nullptr;
    }

    virtual Optional<JsonObject> resolve_read_page_target() override
    {
        if (is_private())
            return {};
        auto owner = epoch_owner_view_id(web_ui_id());
        if (!owner.has_value())
            return {};
        auto build = [](Tab& tab) -> Optional<JsonObject> {
            if (!tab.is_loaded() || tab.view().is_private() == WebView::IsPrivate::Yes)
                return {};
            auto url = tab.url();
            if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials())
                return {};
            JsonObject info;
            info.set("view"sv, tab.view().view_id());
            info.set("url"sv, url.serialize());
            info.set("title"sv, ak_string_from_qstring(tab.title().left(1200)));
            return info;
        };
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = qobject_cast<BrowserWindow*>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            for (int i = 0; i < window->tab_count(); ++i) {
                auto* tab = window->tab_at(i);
                if (tab->is_loaded() && tab->view().view_id() == *owner) {
                    Tab* best = nullptr;
                    u64 best_visit = 0;
                    for (int j = 0; j < window->tab_count(); ++j) {
                        auto* candidate = window->tab_at(j);
                        if (candidate == tab || !candidate->is_loaded() || candidate->view().is_private() == WebView::IsPrivate::Yes)
                            continue;
                        auto url = candidate->url();
                        if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials())
                            continue;
                        u64 visited = candidate->property("epochVisited").toULongLong();
                        if (!best || visited >= best_visit) {
                            best = candidate;
                            best_visit = visited;
                        }
                    }
                    return best ? build(*best) : Optional<JsonObject> {};
                }
                if (auto* dock = tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly)) {
                    auto* dock_view = dock->findChild<WebContentView*>(QString(), Qt::FindDirectChildrenOnly);
                    if (dock_view && dock_view->view_id() == *owner)
                        return build(*tab);
                }
            }
        }
        return {};
    }

    BrowserWindow* owner_window() const
    {
        auto owner = epoch_owner_view_id(web_ui_id());
        if (!owner.has_value())
            return nullptr;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = qobject_cast<BrowserWindow*>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            for (int i = 0; i < window->tab_count(); ++i) {
                auto* tab = window->tab_at(i);
                if (tab->is_loaded() && tab->view().view_id() == *owner)
                    return window;
                if (auto* dock = tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly)) {
                    auto* dock_view = dock->findChild<WebContentView*>(QString(), Qt::FindDirectChildrenOnly);
                    if (dock_view && dock_view->view_id() == *owner)
                        return window;
                }
            }
        }
        return nullptr;
    }

    virtual bool is_temporary_profile() const override { return Application::the().profile_is_temporary(); }

    virtual bool notes_surface_active() const override
    {
        if (is_private())
            return false;
        auto owner = epoch_owner_view_id(web_ui_id());
        if (!owner.has_value())
            return false;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = qobject_cast<BrowserWindow*>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            for (int i = 0; i < window->tab_count(); ++i) {
                auto* tab = window->tab_at(i);
                if (auto* dock = tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly)) {
                    auto* dock_view = dock->findChild<WebContentView*>(QString(), Qt::FindDirectChildrenOnly);
                    if (dock_view && dock_view->view_id() == *owner) {
                        if (tab->is_loaded()) {
                            auto addr = tab->url().serialize();
                            auto sv = addr.bytes_as_string_view();
                            if (sv == "about:notes"sv || sv.starts_with("about:notes?"sv) || sv.starts_with("about:notes#"sv))
                                return true;
                        }
                        if (auto* notes_dock = tab->findChild<QWidget*>(QStringLiteral("EpochNotesDock"), Qt::FindDirectChildrenOnly))
                            return notes_dock->isVisible();
                        return false;
                    }
                }
            }
        }
        return false;
    }

    virtual Optional<String> resolve_front_board() const override
    {
        if (is_private() || is_temporary_profile())
            return {};
        auto owner = epoch_owner_view_id(web_ui_id());
        if (!owner.has_value())
            return {};
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* window = qobject_cast<BrowserWindow*>(widget);
            if (!window || window->is_private() == WebView::IsPrivate::Yes)
                continue;
            auto* tab = window->current_tab();
            if (!tab || !tab->is_loaded() || tab->view().is_private() == WebView::IsPrivate::Yes)
                continue;
            auto* dock = tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly);
            if (!dock)
                continue;
            auto* dock_view = dock->findChild<WebContentView*>(QString(), Qt::FindDirectChildrenOnly);
            if (!dock_view || dock_view->view_id() != *owner)
                continue;
            auto url = tab->url();
            if (url.scheme() != "about"sv || url.serialize_path() != "draw"sv)
                return {};
            auto query = url.query();
            if (!query.has_value() || query->is_empty())
                return "ca11ab1e00000000"_string;
            for (auto part : query->split_view('&')) {
                if (!part.starts_with("id="sv))
                    continue;
                auto id = part.substring_view(3);
                if (id.length() == 16 && all_of(id, [](char ch) {
                        return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
                    })) {
                    return MUST(String::from_utf8(id));
                }
                return {};
            }
            return "ca11ab1e00000000"_string;
        }
        return {};
    }

    virtual void release_agent() override
    {
        if (m_agent)
            m_agent->release_all();
    }

    virtual void release_agent_views(Vector<u64> const& views) override
    {
        if (m_agent)
            m_agent->release_views(views);
    }

    virtual void run_tool_action(JsonObject const& action) override
    {
        auto step = action.get_string("step"sv).value_or(String {});
        auto kind = action.get_string("kind"sv).value_or(String {});
        if (kind.bytes_as_string_view().starts_with("agent_"sv)) {
            if (!m_agent || is_private()) {
                JsonObject err;
                err.set("failed"sv, true);
                err.set("message"sv, "Agent mode is unavailable."_string);
                tool_action_done(move(step), move(err));
                return;
            }
            m_agent->execute(move(step), move(kind), action);
            return;
        }
        auto view_id = action.get_integer<u64>("view"sv);
        u64 gen = ++m_action_generation;
        if (!kind.is_one_of("read_article"sv, "restyle_outline"sv) || !view_id.has_value() || is_private()) {
            JsonObject err;
            err.set("failed"sv, true);
            err.set("message"sv, "That tab is unavailable."_string);
            tool_action_done(move(step), move(err));
            return;
        }
        auto* tab = find_tab_by_view(*view_id);
        if (!tab || !tab->is_loaded() || tab->view().is_private() == WebView::IsPrivate::Yes) {
            JsonObject err;
            err.set("failed"sv, true);
            err.set("message"sv, "That tab is no longer open."_string);
            tool_action_done(move(step), move(err));
            return;
        }
        auto url = tab->url();
        auto title = ak_string_from_qstring(tab->title().left(1200));
        auto pid = tab->view().web_content_pid();
        QPointer<QTimer> alive(&m_timeout);
        QPointer<Tab> tab_guard(tab);
        if (kind == "restyle_outline"sv) {
            tab->view().request_epoch_page_tool("restyle:outline"_string)->when_resolved([this, alive, gen, tab_guard, step, url, title, pid](String const& outline) {
                if (!alive || gen != m_action_generation)
                    return;
                JsonObject result;
                if (!tab_guard || !tab_guard->is_loaded() || tab_guard->view().web_content_pid() != pid || tab_guard->url() != url || outline.is_empty()) {
                    result.set("failed"sv, true);
                    result.set("message"sv, "The page changed before restyling."_string);
                    tool_action_done(step, move(result));
                    return;
                }
                auto parsed = JsonValue::from_string(outline);
                if (parsed.is_error() || !parsed.value().is_object()) {
                    result.set("failed"sv, true);
                    result.set("message"sv, "Could not read page structure."_string);
                    tool_action_done(step, move(result));
                    return;
                }
                auto const& obj = parsed.value().as_object();
                if (obj.get_bool("sensitive"sv).value_or(false)) {
                    result.set("failed"sv, true);
                    result.set("message"sv, "Restyle isn’t available on pages with password, one-time-code or payment fields."_string);
                    tool_action_done(step, move(result));
                    return;
                }
                result.set("url"sv, obj.get_string("url"sv).value_or(url.serialize()));
                result.set("title"sv, obj.get_string("title"sv).value_or(title));
                result.set("outline"sv, outline);
                tool_action_done(step, move(result));
            }).when_rejected([this, alive, gen, step](auto const&) {
                if (!alive || gen != m_action_generation)
                    return;
                JsonObject result;
                result.set("failed"sv, true);
                result.set("message"sv, "Could not read page structure."_string);
                tool_action_done(step, move(result));
            });
            return;
        }
        tab->view().request_epoch_article()->when_resolved([this, alive, gen, tab_guard, step, url, title, pid](String const& capture) {
            if (!alive || gen != m_action_generation)
                return;
            JsonObject result;
            if (!tab_guard || !tab_guard->is_loaded() || tab_guard->view().web_content_pid() != pid || tab_guard->url() != url || capture.is_empty()) {
                result.set("failed"sv, true);
                result.set("message"sv, "The page changed before reading."_string);
                tool_action_done(step, move(result));
                return;
            }
            result.set("url"sv, url.serialize());
            result.set("title"sv, title);
            result.set("capture"sv, capture);
            tool_action_done(step, move(result));
        }).when_rejected([this, alive, gen, step](auto const&) {
            if (!alive || gen != m_action_generation)
                return;
            JsonObject result;
            result.set("failed"sv, true);
            result.set("message"sv, "Couldn't read that page."_string);
            tool_action_done(step, move(result));
        });
    }

    virtual void cancel_tool_action() override
    {
        ++m_action_generation;
        if (m_agent)
            m_agent->cancel_pending();
    }

    virtual void choose_file(JsonValue id) override
    {
        if (m_dialog || QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            reject(id, "The file picker is unavailable."_string);
            return;
        }
        auto* dialog = new QFileDialog(QApplication::activeWindow(), QStringLiteral("Choose a file"));
        m_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setFileMode(QFileDialog::ExistingFile);
        dialog->setOption(QFileDialog::DontResolveSymlinks);
        dialog->setOption(QFileDialog::ReadOnly);
        dialog->setNameFilter(QStringLiteral("Files (*.txt *.md *.markdown *.csv *.tsv *.json *.log *.rst *.png *.jpg *.jpeg *.gif *.webp *.pdf)"));
        QObject::connect(dialog, &QDialog::finished, &m_timeout, [this, dialog, id](int result) {
            m_dialog.clear();
            auto paths = dialog->selectedFiles();
            if (result != QDialog::Accepted || paths.size() != 1) {
                file_chosen(id, {});
                return;
            }
            file_chosen(id, ak_string_from_qstring(paths.first()));
        });
        dialog->open();
    }

    virtual void choose_save_image(JsonValue id, String name, String ext) override
    {
        if (m_dialog || QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            reject(id, "The save dialog is unavailable."_string);
            return;
        }
        auto qext = qstring_from_ak_string(ext);
        auto* dialog = new QFileDialog(QApplication::activeWindow(), QStringLiteral("Save image"));
        m_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->setOption(QFileDialog::DontResolveSymlinks);
        dialog->setDefaultSuffix(qext);
        dialog->setNameFilter(QStringLiteral("%1 image (*.%2)").arg(qext.toUpper(), qext));
        dialog->selectFile(QStringLiteral("Image.") + qext);
        QObject::connect(dialog, &QDialog::finished, &m_timeout, [this, dialog, id, name = move(name)](int result) {
            m_dialog.clear();
            auto paths = dialog->selectedFiles();
            if (result != QDialog::Accepted || paths.size() != 1) {
                image_save_chosen(id, name, {});
                return;
            }
            image_save_chosen(id, name, ak_string_from_qstring(paths.first()));
        });
        dialog->open();
    }

    virtual bool copy_image(StringView mime, ReadonlyBytes bytes) override
    {
        QByteArray raw(reinterpret_cast<char const*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
        char const* format = mime == "image/png"sv ? "PNG"
            : mime == "image/jpeg"sv ? "JPEG"
            : mime == "image/webp"sv ? "WEBP"
            : mime == "image/gif"sv ? "GIF"
            : nullptr;
        auto image = QImage::fromData(raw, format);
        if (image.isNull())
            return false;
        QGuiApplication::clipboard()->setImage(image);
        return true;
    }

    virtual Optional<ByteString> key_for(String const&) override { return {}; }

    virtual void read_key(String const& account, Function<void(Optional<ByteString>)> done) override
    {
        if (Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen") || !Epoch::secret_store_available()) {
            if (done)
                done({});
            return;
        }
        Epoch::Keychain::read_async(account, move(done));
    }

    virtual void edit_key(JsonValue id, String preset, String label, String account, bool remove) override
    {
#if defined(AK_OS_MACOS)
        constexpr auto unavailable_message = "Keychain is unavailable in a temporary profile."sv;
        auto window_title = QStringLiteral("Epoch Next · Keychain");
        auto ok_label = QStringLiteral("Save to Keychain");
#else
        constexpr auto unavailable_message = "System keyring is unavailable."sv;
        auto window_title = QStringLiteral("Epoch Next · Keyring");
        auto ok_label = QStringLiteral("Save to keyring");
#endif
        if (Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen") || !Epoch::secret_store_available()) {
            reject(id, MUST(String::from_utf8(unavailable_message)));
            return;
        }
        if (m_dialog || m_editing_key) {
            reject(id, "Finish the open dialog first."_string);
            return;
        }
        if (remove) {
            m_editing_key = true;
            u64 edit_gen = ++m_key_edit_generation;
            Epoch::Keychain::remove_async(account, [this, alive = m_alive, edit_gen, id, preset](bool removed) {
                if (!*alive || edit_gen != m_key_edit_generation)
                    return;
                m_editing_key = false;
                key_edited(id, preset, true, removed);
            });
            return;
        }

        // A nonblocking native password dialog keeps key material outside the document.
        // Destroying the page disconnects the completion callback and closes the dialog.
        auto* dialog = new QInputDialog(QApplication::activeWindow());
        m_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(window_title);
        dialog->setLabelText(QStringLiteral("%1 API key").arg(qstring_from_ak_string(label)));
        dialog->setTextEchoMode(QLineEdit::Password);
        dialog->setOkButtonText(ok_label);
        QObject::connect(dialog, &QDialog::finished, &m_timeout, [this, dialog, id, preset, account](int result) {
            m_dialog.clear();
            if (result != QDialog::Accepted) {
                reject(id, "Key unchanged"_string);
                return;
            }
            auto bytes = dialog->textValue().trimmed().toUtf8();
            dialog->setTextValue({});
            auto secret = ByteBuffer::copy(bytes.constData(), static_cast<size_t>(bytes.size()));
            bytes.fill(0);
            if (secret.is_error()) {
                key_edited(id, preset, false, false);
                return;
            }
            m_editing_key = true;
            u64 edit_gen = ++m_key_edit_generation;
            Epoch::Keychain::save_async(account, secret.release_value(), [this, alive = m_alive, edit_gen, id, preset](bool saved) {
                if (!*alive || edit_gen != m_key_edit_generation)
                    return;
                m_editing_key = false;
                key_edited(id, preset, false, saved);
            });
        });
        dialog->open();
    }

    virtual void cancel_key_dialog() override
    {
        m_editing_key = false;
        ++m_key_edit_generation;
        if (m_dialog) {
            QObject::disconnect(m_dialog, nullptr, &m_timeout, nullptr);
            m_dialog->reject();
            m_dialog.clear();
        }
    }

    virtual void request(String provider, String kind, ByteString key, ByteString body, ByteString session_id) override
    {
        auto* hub = HubConnection::the_if_connected();
        if (!hub) {
            finish(true, {});
            return;
        }
        m_timeout.start(kind == "models"sv ? 30000 : 120000);
        m_request = hub->stream_epoch_provider(move(provider), move(kind), move(key), move(body), move(session_id), [this](ReadonlyBytes bytes) {
                m_timeout.start();
                receive_bytes(bytes); }, [this](HubConnection::RequestResponse response) {
                m_timeout.stop();
                m_request.clear();
                finish(response.had_network_error, response.response_code, move(response.body)); });
    }

    virtual void cancel_request() override
    {
        m_timeout.stop();
        if (auto* hub = HubConnection::the_if_connected(); hub && m_request.has_value())
            hub->stop_request(*m_request);
        m_request.clear();
    }

    QTimer m_timeout;
    QTimer m_voice_silence;
    Function<void()> m_on_voice_silence;
    QPointer<QDialog> m_dialog;
    Optional<u64> m_request;
    u64 m_action_generation { 0 };
    OwnPtr<ChatAgent> m_agent;
    std::shared_ptr<bool> m_alive { std::make_shared<bool>(true) };
    bool m_editing_key { false };
    u64 m_key_edit_generation { 0 };
};

void register_chat_page(WebUIPages& pages)
{
    pages.register_page("chat"_string, "Chat"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<ChatPage>(id, is_private);
    });
}

}
