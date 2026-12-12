/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/BrowserTools.h>
#include <Dot/Looks.h>
#include <Dot/Paper/Paper.h>
#include <Dot/Presentation.h>
#include <Dot/Spaces.h>
#include <LibCore/Promise.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QUuid>

namespace Ladybird {

static bool available(WebContentView& view)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    return window && window == Application::the().active_window_if_any() && window->current_tab()
        && &window->view() == &view && !dot_presenting(*window) && view.isVisible() && !view.is_loading()
        && view.is_private() == WebView::IsPrivate::No && view.view_id() && view.web_content_pid() > 0;
}

static Optional<String> library_source(WebContentView& view)
{
    auto url = view.url();
    if (url.scheme() != "about"sv)
        return {};
    auto path = url.serialize_path();
    if (path == "notes"sv)
        return "note"_string;
    if (path == "reading-list"sv)
        return "reading"_string;
    if (path == "draw"sv)
        return "drawing"_string;
    return {};
}

static String prepare(WebContentView& view, StringView kind, JsonObject fields, bool prefer_print)
{
    if (!available(view))
        return "Open a document in a regular tab first"_string;
    if (auto* existing = view.window()->findChild<QDialog*>("dotPaperPreview")) {
        existing->raise();
        existing->activateWindow();
        return {};
    }
    fields.set("private"sv, false);
    auto result = Dot::answer(MUST(String::formatted("paper:{}", kind)), move(fields));
    if (!result.has_value() || !result->is_object())
        return "Could not prepare this document"_string;
    auto& document = result->as_object();
    if (document.get_bool("ok"sv) != true)
        return document.get_string("message"sv).value_or("Could not prepare this document"_string);
    Paper::preview(view, move(document), prefer_print);
    return {};
}

void install_dot_print(BrowserWindow& window)
{
    auto* shortcut = new QShortcut(QKeySequence::Print, &window, [&window] {
        if (window.current_tab())
            open_dot_paper(window.view(), true);
    });
    shortcut->setObjectName("dotPrintShortcut");
}

void open_dot_paper(WebContentView& view, bool prefer_print)
{
    if (!available(view))
        return show_dot_notice(view, "Open a document in a regular tab first");
    if (library_source(view).has_value()) {
        // A browser shortcut has no renderer activation. Ask only the owning
        // document for its current (possibly unsaved) content, once.
        auto nonce = QUuid::createUuid().toString(QUuid::Id128);
        view.setProperty("dotPaperNonce", nonce);
        view.setProperty("dotPaperPrint", prefer_print);
        if (!ThemedPage::request_paper(view, ak_string_from_qstring(nonce))) {
            view.setProperty("dotPaperNonce", {});
            return show_dot_notice(view, "Wait for the document to open");
        }
        QTimer::singleShot(5000, &view, [&view, nonce] {
            if (view.property("dotPaperNonce").toString() == nonce) {
                view.setProperty("dotPaperNonce", {});
                if (available(view))
                    show_dot_notice(view, "Open a note, article or drawing first");
            }
        });
        return;
    }
    if (!view.url().scheme().is_one_of("http"sv, "https"sv) || view.url().includes_credentials()
        || view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone))
        return show_dot_notice(view, "Choose a web page, note, article or drawing to print");

    QPointer<WebContentView> source(&view);
    auto changed = [source] {
        if (source)
            show_dot_notice(*source, "Could not read the page. Try again once it has loaded.");
    };
    view.request_dot_article()->when_resolved([source, address = view.url(), pid = view.web_content_pid(), prefer_print, changed](String const& capture) {
        if (!source || !available(*source) || source->url() != address || source->web_content_pid() != pid)
            return;
        if (capture.is_empty())
            return changed();
        JsonObject page;
        page.set("url"sv, address.serialize());
        auto title = source->title().utf16_view();
        auto text = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(1000))).to_utf8(AllowLonelySurrogates::No);
        page.set("title"sv, text.is_error() ? String {} : text.release_value());
        page.set("capture"sv, capture);
        auto error = prepare(*source, "page"sv, move(page), prefer_print);
        if (!error.is_empty())
            show_dot_notice(*source, qstring_from_ak_string(error));
    }).when_rejected([changed](auto const&) { changed(); });
}

bool handle_dot_paper(u64 page_id, String const& name, JsonValue const& data, Function<bool()> activate, Dot::PageMessageSender const& send)
{
    if (name != "dot:call"sv || !data.is_object() || data.as_object().get_string("method"sv) != "paper:preview"sv)
        return false;
    auto const& request = data.as_object();
    auto open = [&]() -> String {
        auto* window = regular_window_for_dot_page(page_id);
        auto payload = request.get_object("data"sv);
        if (!window || !payload.has_value())
            return "Open a document in the active tab"_string;
        auto& view = window->view();
        auto kind = library_source(view);
        if (!kind.has_value())
            return "This page cannot be printed"_string;
        auto nonce = qstring_from_ak_string(payload->get_string("nonce"sv).value_or(String {}));
        bool from_bar = !nonce.isEmpty() && view.property("dotPaperNonce").toString() == nonce;
        if (!from_bar && (!nonce.isEmpty() || !activate()))
            return "Choose Print again"_string;
        view.setProperty("dotPaperNonce", {});
        if (!payload->has("id"sv)) {
            if (from_bar)
                show_dot_notice(view, "Open a note, article or drawing first");
            return "Open a note, article or drawing first"_string;
        }
        return prepare(view, *kind, *payload, from_bar && view.property("dotPaperPrint").toBool());
    };
    auto error = open();
    JsonObject result;
    result.set("ok"sv, error.is_empty());
    if (!error.is_empty())
        result.set("message"sv, error);
    JsonObject reply;
    reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
    reply.set("ok"sv, true);
    reply.set("result"sv, move(result));
    send("dot:reply"_string, move(reply));
    return true;
}

}
