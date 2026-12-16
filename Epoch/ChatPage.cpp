/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <Epoch/ChatBridge.h>
#include <Epoch/ChatPage.h>
#include <Epoch/ChatSources.h>
#include <Epoch/Keychain.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <Epoch/Looks.h>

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
        m_timeout.setSingleShot(true);
        QObject::connect(&m_timeout, &QTimer::timeout, &m_timeout, [this] {
            cancel_request();
            finish(true, {});
        });
    }

    virtual ~ChatPage() override
    {
        cancel();
        cancel_key_dialog();
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& payload) override { send_message(name, payload); }

    virtual bool unlock_memories(StringView slot, bool create, u64 owner) override
    {
        if (Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen"))
            return false;
        return Epoch::Keychain::unlock_memories(slot, create, owner);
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

    virtual Optional<ByteString> key_for(String const& account) override
    {
        if (Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen"))
            return {};
        return Epoch::Keychain::read(account);
    }

    virtual void edit_key(JsonValue id, String preset, String label, String account, bool remove) override
    {
        if (Application::the().profile_is_temporary() || QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            reject(id, "Keychain is unavailable in a temporary profile."_string);
            return;
        }
        if (m_dialog) {
            reject(id, "Finish the open dialog first."_string);
            return;
        }
        if (remove) {
            key_edited(id, preset, true, Epoch::Keychain::remove(account));
            return;
        }

        // A nonblocking native password dialog keeps key material outside the document.
        // Destroying the page disconnects the completion callback and closes the dialog.
        auto* dialog = new QInputDialog(QApplication::activeWindow());
        m_dialog = dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(QStringLiteral("Epoch Next · Keychain"));
        dialog->setLabelText(QStringLiteral("%1 API key").arg(qstring_from_ak_string(label)));
        dialog->setTextEchoMode(QLineEdit::Password);
        dialog->setOkButtonText(QStringLiteral("Save to Keychain"));
        QObject::connect(dialog, &QDialog::finished, &m_timeout, [this, dialog, id, preset, account](int result) {
            m_dialog.clear();
            if (result != QDialog::Accepted) {
                reject(id, "Key unchanged"_string);
                return;
            }
            auto bytes = dialog->textValue().trimmed().toUtf8();
            dialog->setTextValue({});
            bool saved = Epoch::Keychain::save(account, { reinterpret_cast<u8 const*>(bytes.constData()), static_cast<size_t>(bytes.size()) });
            bytes.fill(0);
            key_edited(id, preset, false, saved);
        });
        dialog->open();
    }

    virtual void cancel_key_dialog() override
    {
        if (m_dialog) {
            QObject::disconnect(m_dialog, nullptr, &m_timeout, nullptr);
            m_dialog->reject();
            m_dialog.clear();
        }
    }

    virtual void request(String provider, String kind, ByteString key, ByteString body) override
    {
        auto* hub = HubConnection::the_if_connected();
        if (!hub) {
            finish(true, {});
            return;
        }
        m_timeout.start(kind == "models"sv ? 30000 : 120000);
        m_request = hub->stream_epoch_provider(move(provider), move(kind), move(key), move(body), [this](ReadonlyBytes bytes) {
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
    QPointer<QDialog> m_dialog;
    Optional<u64> m_request;
};

void register_chat_page(WebUIPages& pages)
{
    pages.register_page("chat"_string, "Chat"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<ChatPage>(id, is_private);
    });
}

}
