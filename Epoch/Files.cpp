/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Files.h>
#include <Epoch/LabBridge.h>
#include <Epoch/Looks.h>
#include <Epoch/Spaces.h>
#include <LibURL/Parser.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebContentView.h>

#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPointer>

namespace Ladybird {

class FilesPage final : public ThemedPage
    , public Epoch::LabBridge {
public:
    FilesPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Epoch::LabBridge(is_private == WebView::IsPrivate::Yes)
    {
    }

    virtual ~FilesPage() override
    {
        if (m_dialog) {
            QObject::disconnect(m_dialog, nullptr, &m_context, nullptr);
            m_dialog->reject();
        }
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }

    virtual void choose_path(Optional<String> const& export_name) override
    {
        auto* window = regular_window_for_epoch_page(web_ui_id());
        if (!window || m_dialog)
            return file_chosen({});
        auto* dialog = new QFileDialog(window, export_name.has_value() ? QStringLiteral("Export a copy") : QStringLiteral("Import a copy into Files"));
        m_dialog = dialog;
        dialog->setObjectName(QStringLiteral("epochFilesPicker"));
        if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
            dialog->setOption(QFileDialog::DontUseNativeDialog);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setOption(QFileDialog::DontResolveSymlinks);
        if (export_name.has_value()) {
            auto basename = qstring_from_ak_string(*export_name);
            auto suffix = QFileInfo(basename).suffix();
            dialog->setAcceptMode(QFileDialog::AcceptSave);
            dialog->setDefaultSuffix(suffix);
            dialog->setNameFilter(QStringLiteral("%1 file (*.%2)").arg(suffix.toUpper(), suffix));
            dialog->selectFile(basename);
        } else {
            dialog->setFileMode(QFileDialog::ExistingFile);
            dialog->setOption(QFileDialog::ReadOnly);
            dialog->setNameFilter(QStringLiteral("Data, text and images up to 2 MiB (*.txt *.md *.markdown *.log *.rst *.csv *.tsv *.json *.png *.jpg *.jpeg *.gif *.webp)"));
        }
        QObject::connect(dialog, &QDialog::finished, &m_context, [this, window, dialog](int status) {
            m_dialog.clear();
            auto paths = dialog->selectedFiles();
            if (status != QDialog::Accepted || paths.size() != 1 || regular_window_for_epoch_page(web_ui_id()) != window)
                return file_chosen({});
            file_chosen(ak_string_from_qstring(paths.first()));
        });
        dialog->open();
    }

    QObject m_context;
    QPointer<QFileDialog> m_dialog;
};

void register_files_page(WebUIPages& pages)
{
    pages.register_page("files"_string, "Files"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<FilesPage>(id, is_private);
    });
}

void open_epoch_lab(WebContentView& view, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    if (view.is_private() == WebView::IsPrivate::Yes)
        return show_epoch_notice(view, "Open Files in a regular window");
    if (input.length() > 4096)
        return show_epoch_notice(view, "Keep this calculation under 256 characters");
    JsonObject fields;
    fields.set("input"sv, MUST(String::from_utf8(input)));
    auto route = Epoch::answer("lab:prepare"sv, move(fields));
    auto address = route.has_value() && route->is_object() ? route->as_object().get_string("url"sv) : OptionalNone {};
    if (!address.has_value()) {
        auto message = route.has_value() && route->is_object() ? route->as_object().get_string("message"sv) : OptionalNone {};
        return show_epoch_notice(view, qstring_from_ak_string(message.value_or("Files unavailable"_string)));
    }
    if (auto url = URL::Parser::basic_parse(*address); url.has_value())
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
}

}
