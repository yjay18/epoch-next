/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <Dot/BrowserTools.h>
#include <Dot/ChatDock.h>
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

static bool chat_enabled()
{
    auto result = Dot::answer("chat:enabled"sv);
    return result.has_value() && result->is_object() && result->as_object().get_bool("enabled"sv).value_or(false);
}

static void capture_article(WebContentView& view, String method, String quote = {}, bool summary = false, String input = {})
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
    view.request_dot_article()->when_resolved([source, url, method, title = move(bounded_title), quote = move(quote), summary, input = move(input)](String const& capture) {
        if (!source || !can_capture(*source) || source->url() != url)
            return;
        JsonObject payload;
        payload.set("url"sv, url.serialize());
        payload.set("title"sv, title);
        payload.set("capture"sv, capture);
        payload.set("quote"sv, quote);
        if (!input.is_empty())
            payload.set("input"sv, input);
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
        if (method == "chat:capture"sv) {
            if (auto id = result.get_string("id"sv); id.has_value())
                open_chat_dock(*source, *id, summary);
        } else if (method == "reading:preview"sv) {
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

void ask_about_page(WebContentView& view, bool summary, StringView input)
{
    if (view.is_private() == WebView::IsPrivate::Yes) {
        show_notice(view, "Chat isn’t available in private windows");
        return;
    }
    if (!chat_enabled()) {
        view.open_url_in_new_tab(URL::URL::about("chat"sv), Web::HTML::ActivateTab::Yes);
        return;
    }
    if (input.length() > 2048) {
        show_notice(view, "Question too long. Use the Chat panel instead");
        return;
    }
    capture_article(view, "chat:capture"_string, {}, summary, MUST(String::from_utf8(input)));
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
        if (command->url == "about:chat?action=ask"sv) {
            ask_about_page(view, false, text);
            return true;
        }
        return handle_dot_command(view, command->url);
    }
    if (text == "about:reading-list?action=reader"sv)
        capture_article(view, "reading:preview"_string);
    else if (text == "about:reading-list?action=save"sv)
        capture_article(view, "reading:capture"_string);
    else if (text.is_one_of("about:chat?action=ask"sv, "about:chat?action=tldr"sv))
        ask_about_page(view, text.ends_with("=tldr"sv));
    else if (text == "about:chat?action=panel"sv)
        toggle_chat_dock(view);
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
        if (chat_enabled()) {
            add_menu_action(menu, "Ask about selection"sv, [source, url, selection = *request.selected_text] {
                if (!source || !can_capture(*source) || source->url() != url)
                    return;
                JsonObject data;
                data.set("url"sv, url.serialize());
                if (source->title().length_in_code_units() > 1000 || selection.bytes().size() > 128 * KiB) {
                    show_notice(*source, "Choose a shorter passage or use Ask about page");
                    return;
                }
                auto title = source->title().utf16_view().to_utf8(AllowLonelySurrogates::No);
                if (title.is_error())
                    return;
                data.set("title"sv, title.release_value());
                data.set("selection"sv, selection);
                auto result = Dot::answer("chat:capture"sv, move(data));
                if (result.has_value() && result->is_object() && result->as_object().get_string("id"sv).has_value())
                    open_chat_dock(*source, *result->as_object().get_string("id"sv));
                else if (result.has_value() && result->is_object() && result->as_object().get_string("message"sv).has_value())
                    show_notice(*source, qstring_from_ak_string(*result->as_object().get_string("message"sv)));
                else
                    show_notice(*source, "Choose a shorter passage");
            });
        }
    } else {
        add_menu_action(menu, "Reader mode"sv, action("reading:preview"_string));
        add_menu_action(menu, "Save to reading list"sv, action("reading:capture"_string));
        add_menu_action(menu, "Reading list"sv, [source] {
            if (source)
                source->open_url_in_new_tab(URL::URL::about("reading-list"sv), Web::HTML::ActivateTab::Yes);
        });
        if (chat_enabled()) {
            menu.addSeparator();
            add_menu_action(menu, "Ask about page"sv, action("chat:capture"_string));
            add_menu_action(menu, "Summarize page"sv, [source, url] {
                if (source && source->url() == url)
                    ask_about_page(*source, true);
            });
        }
    }
}

}
