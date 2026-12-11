/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <Dot/BrowserTools.h>
#include <Dot/Dot.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebView/ContextMenuRequest.h>
#include <UI/Qt/Menu.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebContentView.h>

#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QTimer>

namespace Ladybird {

static void show_notice(WebContentView& view, QString const& message)
{
    auto* label = new QLabel(&view);
    label->setTextFormat(Qt::PlainText);
    label->setText(message);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setStyleSheet("color:#faf9f6; background:#252526; padding:9px 16px; border-radius:9px; font-size:13px;");
    label->adjustSize();
    label->move(qMax(0, (view.width() - label->width()) / 2), qMax(0, view.height() - label->height() - 28));
    label->show();
    QTimer::singleShot(2400, label, &QObject::deleteLater);
}

static bool can_capture(WebContentView& view)
{
    auto url = view.url();
    return view.is_private() == WebView::IsPrivate::No && url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials();
}

static void capture_article(WebContentView& view, String method, String quote = {})
{
    if (!can_capture(view)) {
        show_notice(view, "Choose a web page in a regular window");
        return;
    }

    auto url = view.url();
    QPointer<WebContentView> source(&view);
    auto title = view.title().utf16_view();
    auto text = title.substring_view(0, min(title.length_in_code_units(), static_cast<size_t>(1000))).to_utf8(AllowLonelySurrogates::No);
    auto bounded_title = text.is_error() ? String {} : text.release_value();
    view.request_dot_article()->when_resolved([source, url, method, title = move(bounded_title), quote = move(quote)](String const& capture) {
        if (!source || !can_capture(*source) || source->url() != url)
            return;
        JsonObject payload;
        payload.set("url"sv, url.serialize());
        payload.set("title"sv, title);
        payload.set("capture"sv, capture);
        payload.set("quote"sv, quote);
        auto reply = Dot::answer(method, move(payload));
        if (!reply.has_value() || !reply->is_object()) {
            show_notice(*source, "No article found");
            return;
        }
        auto const& result = reply->as_object();
        if (!result.get_bool("ok"sv).value_or(false)) {
            show_notice(*source, qstring_from_ak_string(result.get_string("message"sv).value_or("No article found"_string)));
            return;
        }
        if (method == "reading:preview"sv) {
            if (auto id = result.get_string("id"sv); id.has_value()) {
                auto destination = URL::Parser::basic_parse(MUST(String::formatted("about:reading-list?id={}", *id)));
                if (destination.has_value())
                    source->open_url_in_new_tab(*destination, Web::HTML::ActivateTab::Yes);
            }
        } else {
            show_notice(*source, method == "reading:clip"sv ? "Highlight saved to reading list" : "Saved to reading list");
        }
    }).when_rejected([source](auto const&) {
        if (source)
            show_notice(*source, "Couldn’t read this page");
    });
}

bool handle_dot_command(WebContentView& view, StringView input)
{
    auto text = input.trim_whitespace();
    // A selected omnibox suggestion commits its resolved URL. Only the location bar can run
    // these commands. Navigating to the same URL from a web page never initiates a capture.
    if (text.starts_with('/')) {
        auto command = Dot::resolve_bar_input(text);
        if (!command.has_value())
            return false;
        return handle_dot_command(view, command->url);
    }
    if (text == "about:reading-list?action=reader"sv)
        capture_article(view, "reading:preview"_string);
    else if (text == "about:reading-list?action=save"sv)
        capture_article(view, "reading:capture"_string);
    else
        return false;
    return true;
}

void add_dot_page_actions(QMenu& menu, WebContentView& view, WebView::ContextMenuRequest const& request)
{
    if (!can_capture(view) || request.is_editable)
        return;
    QPointer<WebContentView> source(&view);
    auto url = view.url();
    auto action = [source, url](String method, String quote = {}) {
        return [source, url, method = move(method), quote = move(quote)] {
            if (source && source->url() == url)
                capture_article(*source, method, quote);
        };
    };
    if (request.selected_text.has_value()) {
        add_menu_action(menu, "Save highlight"sv, action("reading:clip"_string, *request.selected_text));
    } else {
        add_menu_action(menu, "Reader mode"sv, action("reading:preview"_string));
        add_menu_action(menu, "Save to reading list"sv, action("reading:capture"_string));
        add_menu_action(menu, "Reading list"sv, [source] {
            if (source)
                source->open_url_in_new_tab(URL::URL::about("reading-list"sv), Web::HTML::ActivateTab::Yes);
        });
    }
}

}
