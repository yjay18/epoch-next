/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <Dot/Dot.h>
#include <Dot/DotPage.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMenu>

namespace Ladybird {

static void sync_dot_new_tab_page_url()
{
    auto& settings = Application::settings();
    if (auto next = Dot::synced_new_tab_url(settings.new_tab_page_url().serialize()); next.has_value()) {
        if (auto parsed = URL::Parser::basic_parse(*next); parsed.has_value())
            settings.set_new_tab_page_url(parsed.release_value());
    }
}

static bool is_settings_update_message(StringView name, JsonValue const& data)
{
    if (name == "setDotSettings"sv)
        return true;
    if (name == "dot:call"sv && data.is_object())
        return data.as_object().get_string("method"sv) == "setDotSettings"sv;
    return false;
}

DotPage::DotPage(u64 web_ui_id, bool allow_notes)
    : WebUIPage(web_ui_id)
    , m_allow_notes(allow_notes)
    , m_sender_token(Dot::register_page_sender([this](String const& name, JsonValue const& data) {
        if (!name.bytes_as_string_view().starts_with("docs:"sv) || m_allow_notes)
            send_message(name, data);
    }))
{
}

DotPage::~DotPage()
{
    Dot::unregister_page_sender(m_sender_token);
}

void DotPage::received_message(String const& name, JsonValue const& data)
{
    auto method = name == "dot:call"sv && data.is_object()
        ? data.as_object().get_string("method"sv).value_or(String {})
        : name;
    if (method.bytes_as_string_view().starts_with("docs:"sv) && (!m_allow_notes || method == "docs:copy"sv)) {
        if (name != "dot:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        JsonObject result;
        bool copied = false;
        if (m_allow_notes) {
            if (auto payload = request.get_object("data"sv); payload.has_value()) {
                if (auto markdown = payload->get_string("markdown"sv); markdown.has_value() && markdown->bytes().size() <= 1024 * 1024) {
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
        send_message("dot:reply"_string, JsonValue { move(reply) });
        return;
    }
    bool replied = Dot::dispatch_page_message(name, data, [this](String const& reply_name, JsonValue const& reply_data) {
        send_message(reply_name, reply_data);
    }, [](bool folder) -> Optional<String> {
        if (QGuiApplication::platformName() == QStringLiteral("offscreen"))
            return {};
        auto path = folder
            ? QFileDialog::getExistingDirectory(nullptr, QStringLiteral("Export Markdown with images"))
            : QFileDialog::getSaveFileName(nullptr, QStringLiteral("Export Markdown"), QStringLiteral("Note.md"), QStringLiteral("Markdown (*.md)"));
        if (path.isEmpty())
            return {};
        auto utf8 = path.toUtf8();
        return String::from_utf8_with_replacement_character({ reinterpret_cast<u8 const*>(utf8.constData()), static_cast<size_t>(utf8.size()) });
    });
    if (replied && is_settings_update_message(name, data))
        sync_dot_new_tab_page_url();
}

void register_dot_pages(WebUIPages& pages)
{
    sync_dot_new_tab_page_url();
    pages.register_page("dot"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id);
    });
    pages.register_page("notes"_string, "Notes"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id, is_private == WebView::IsPrivate::No);
    });
    pages.register_page("dot-settings"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id);
    });
}

void adjust_dot_help_menu(QMenu& help_menu)
{
    if (Dot::shows_feedback_menu())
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
