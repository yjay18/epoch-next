/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Outline.h>
#include <LibCore/Promise.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QMenu>
#include <QPointer>

namespace Ladybird {

static u64 s_position_generation;

void clear_epoch_positions()
{
    ++s_position_generation;
    (void)Epoch::answer("outline:clear"sv, JsonObject {});
}

static bool page_for_outline(WebContentView& view)
{
    auto const url = view.url();
    return view.is_private() == WebView::IsPrivate::No && view.view_id() && !view.is_loading()
        && url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials()
        && url.serialize().bytes().size() <= 4096;
}

static bool same_page(QPointer<WebContentView> const& view, URL::URL const& url, pid_t pid)
{
    if (!view || view->web_content_pid() != pid || !page_for_outline(*view) || view->url() != url)
        return false;
    auto* window = qobject_cast<BrowserWindow*>(view->window());
    return window && window->current_tab() && &window->view() == view.data();
}

void mark_epoch_position(WebContentView& view)
{
    if (!page_for_outline(view))
        return;
    auto url = view.url();
    view.request_epoch_page_tool("position"_string)->when_resolved([url, generation = s_position_generation](String const& result) {
        if (s_position_generation != generation)
            return;
        auto value = JsonValue::from_string(result);
        if (!value.is_error() && value.value().is_object() && value.value().as_object().get_string("url"sv) == url.serialize())
            (void)Epoch::answer("outline:mark"sv, value.release_value());
    });
}

void show_epoch_outline(WebContentView& view)
{
    if (!page_for_outline(view)) {
        show_epoch_notice(view, "Open a web page in a regular window first");
        return;
    }
    auto url = view.url();
    QPointer<WebContentView> source(&view);
    auto pid = view.web_content_pid();
    auto stale = [source] {
        if (source)
            show_epoch_notice(*source, "The page changed. Open the outline again.");
    };
    view.request_epoch_page_tool("read"_string)->when_resolved([source, url, pid, stale](String const& result) {
        if (!same_page(source, url, pid))
            return;
        auto raw = JsonValue::from_string(result);
        if (raw.is_error() || !raw.value().is_object() || raw.value().as_object().get_string("url"sv) != url.serialize()) {
            stale();
            return;
        }
        auto reply = Epoch::answer("outline:menu"sv, raw.release_value());
        if (!reply.has_value() || !reply->is_array() || reply->as_array().is_empty()) {
            show_epoch_notice(*source, "No outline found on this page");
            return;
        }
        auto* menu = new QMenu(source);
        menu->setObjectName("epochPageOutline");
        menu->setTitle("Page outline");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        for (auto const& item : reply->as_array().values()) {
            auto const& row = item.as_object();
            auto command = row.get_string("command"sv);
            if (!command.has_value())
                continue;
            auto label = qstring_from_ak_string(row.get_string("label"sv).value_or(String {}));
            auto depth = row.get_integer<int>("depth"sv).value_or(0);
            auto text = QString(depth * 4, ' ') + label.replace("&", "&&");
            if (row.get_bool("marked"sv).value_or(false))
                text += "   ·   You stopped here";
            auto* action = menu->addAction(text);
            if (row.get_bool("here"sv).value_or(false))
                menu->setActiveAction(action);
            QObject::connect(action, &QAction::triggered, source, [source, url, pid, command = command.release_value(), stale] {
                if (!same_page(source, url, pid)) {
                    stale();
                    return;
                }
                source->request_epoch_page_tool(command)->when_resolved([stale](String const& response) {
                    if (response != "ok"sv)
                        stale();
                }).when_rejected([stale](auto const&) { stale(); });
            });
            if (row.get_bool("resume"sv).value_or(false))
                menu->addSeparator();
        }
        menu->popup(source->mapToGlobal(QPoint(50, 0)));
    }).when_rejected([stale](auto const&) { stale(); });
}

}
