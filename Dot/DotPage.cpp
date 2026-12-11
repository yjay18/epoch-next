/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Dot/Dot.h>
#include <Dot/DotPage.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMenu>
#include <QImage>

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

DotPage::DotPage(u64 web_ui_id, bool allow_notes, WebView::IsPrivate is_private)
    : WebUIPage(web_ui_id)
    , m_private(is_private == WebView::IsPrivate::Yes)
    , m_allow_notes(allow_notes && !m_private)
    , m_sender_token(Dot::register_page_sender([this](String const& name, JsonValue const& data) {
        if (m_allow_notes || (!name.bytes_as_string_view().starts_with("docs:"sv) && !name.bytes_as_string_view().starts_with("draw:"sv)))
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
    bool is_draw = method.bytes_as_string_view().starts_with("draw:"sv);
    bool is_docs = method.bytes_as_string_view().starts_with("docs:"sv);
    if (((is_draw || is_docs) && !m_allow_notes) || (m_private && method == "setDotSettings"sv) || method == "docs:copy"sv || method == "draw:copy"sv) {
        if (name != "dot:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        JsonObject result;
        bool copied = false;
        if (m_allow_notes && name == "dot:call"sv) {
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
        send_message("dot:reply"_string, JsonValue { move(reply) });
        return;
    }
    bool replied = Dot::dispatch_page_message(name, data, [this, &method](String const& reply_name, JsonValue const& reply_data) {
        if (method == "draw:card-sources"sv && reply_data.is_object()) {
            auto reply = reply_data.as_object();
            if (auto result = reply.get_object("result"sv); result.has_value()) {
                JsonArray tabs;
                auto* window = Application::the().active_window_if_any();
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
        if (method == "docs:drawing-open"sv && reply_data.is_object()) {
            auto result = reply_data.as_object().get_object("result"sv);
            if (result.has_value() && result->get_bool("ok"sv).value_or(false)) {
                if (auto id = result->get_string("id"sv); id.has_value()) {
                    auto address = MUST(String::formatted("about:draw?id={}", *id));
                    auto* window = Application::the().non_private_window_if_any();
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
        sync_dot_new_tab_page_url();
}

void register_dot_pages(WebUIPages& pages)
{
    sync_dot_new_tab_page_url();
    pages.register_page("dot"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id, false, is_private);
    });
    pages.register_page("draw"_string, "Drawing"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id, true, is_private);
    });
    pages.register_page("notes"_string, "Notes"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id, true, is_private);
    });
    pages.register_page("dot-settings"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id, false, is_private);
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
