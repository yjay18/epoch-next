/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Highlights/Menu.h>
#include <Epoch/Highlights/Storage.h>
#include <Epoch/Watch/Source.h>
#include <LibCore/Promise.h>
#include <LibWebView/ContextMenuRequest.h>
#include <QApplication>
#include <QMenu>
#include <QTimer>
#include <UI/Qt/Menu.h>

namespace Ladybird {
namespace {

u64 s_generation;

bool ok(Optional<JsonValue> const& reply)
{
    return reply.has_value() && reply->is_object() && reply->as_object().get_bool("ok"sv) == true;
}

Optional<JsonArray> plan(WebContentView& view)
{
    auto source = Watch::source(view, false);
    if (!source.has_value())
        return {};
    auto result = Epoch::answer("highlights:plan"sv, source.release_value());
    if (!ok(result))
        return {};
    auto marks = result->as_object().get_array("marks"sv);
    if (!marks.has_value())
        return {};
    return move(*marks);
}

struct Target {
    QPointer<WebContentView> view;
    URL::URL url;
    pid_t pid;
    u64 generation;

    explicit Target(WebContentView& source)
        : view(&source)
        , url(source.url())
        , pid(source.web_content_pid())
        , generation(s_generation)
    {
    }

    bool current(bool foreground = true) const
    {
        return view && generation == s_generation && view->web_content_pid() == pid && view->url() == url && Watch::source(*view, foreground).has_value();
    }
};

void restore(WebContentView& view, bool retry)
{
    auto marks = plan(view);
    if (!marks.has_value() || marks->is_empty()) {
        if (view.property("epochHasHighlights").toBool()) {
            view.setProperty("epochHasHighlights", false);
            if (view.view_id() && view.url().scheme().is_one_of("http"sv, "https"sv))
                (void)view.request_epoch_page_tool("marks:clear"_string);
        }
        return;
    }
    view.setProperty("epochHasHighlights", true);
    auto expected = marks->size();
    JsonObject query;
    query.set("marks"sv, marks.release_value());
    auto promise = view.request_epoch_page_tool(MUST(String::formatted("marks:{}", query.serialized())));
    if (retry) {
        promise->when_resolved([target = Target(view), expected](String const& result) {
            if (target.current(false) && result.bytes_as_string_view().to_number<size_t>().value_or(0) < expected) {
                // One bounded retry for articles populated just after load.
                QTimer::singleShot(1450, target.view, [target] {
                    if (target.current(false))
                        restore(*target.view, false);
                });
            }
        });
    }
}

// Resubmit only to live views. Restoring marks never wakes a sleeping tab.
void changed(URL::URL const* saved = nullptr)
{
    ++s_generation;
    for (auto* widget : QApplication::allWidgets()) {
        auto* view = qobject_cast<WebContentView*>(widget);
        if (!view || !view->view_id() || view->is_private() == WebView::IsPrivate::Yes)
            continue;
        if (saved ? view->url().equals(*saved, URL::ExcludeFragment::Yes) : view->property("epochHasHighlights").toBool())
            restore(*view, false);
    }
}

void change(Target const& target, StringView action, JsonObject request)
{
    if (!target.current())
        return;
    auto reply = Epoch::answer(action, move(request));
    if (!ok(reply)) {
        auto message = QString("Could not save this highlight");
        if (reply.has_value() && reply->is_object()) {
            if (auto why = reply->as_object().get_string("message"sv); why.has_value())
                message = qstring_from_ak_string(*why);
        }
        return show_epoch_notice(*target.view, message);
    }
    changed(&target.url);
    if (action == "highlights:add"sv)
        show_epoch_notice(*target.view, reply->as_object().get_bool("duplicate"sv).value_or(false) ? "Already highlighted" : "Highlighted on this page");
    else
        show_epoch_notice(*target.view, action == "highlights:page"sv ? "Page highlights cleared" : "Highlight removed");
}

void highlight(Target const& target, String const& quote)
{
    if (!target.current())
        return;
    if (quote.bytes().size() > 8192)
        return show_epoch_notice(*target.view, "Select up to 1,000 characters");
    auto promise = target.view->request_epoch_page_tool("marks:{\"grab\":true}"_string);
    promise->when_resolved([target, quote](String const& result) {
        if (!target.current())
            return;
        auto anchor = JsonValue::from_string(result);
        if (anchor.is_error() || !anchor.value().is_object()) {
            show_epoch_notice(*target.view, "Select a distinct passage of up to 1,000 characters");
            return;
        }
        auto request = Watch::source(*target.view, true).release_value();
        request.set("quote"sv, quote);
        request.set("anchor"sv, anchor.release_value());
        change(target, "highlights:add"sv, move(request));
    });
    promise->when_rejected([target](Error const&) {
        if (target.current())
            show_epoch_notice(*target.view, "Highlights are unavailable on this page");
    });
}

void forget(StringView action, JsonObject query)
{
    query.set("private"sv, false);
    if (!ok(Epoch::answer(action, move(query)))) {
        warnln("Unable to clear saved Epoch Next page highlights");
        return;
    }
    changed();
}

}

void epoch_visit_highlights(WebContentView& view)
{
    if (view.is_private() == WebView::IsPrivate::Yes || !view.view_id())
        return;
    if (!view.property("epochHasHighlights").toBool()
        && (!view.url().scheme().is_one_of("http"sv, "https"sv) || !Epoch::page_has_highlights(view.url().serialize())))
        return;
    // The title, address and loading state arrive in separate Hub updates.
    if (view.property("epochMarksPending").toBool())
        return;
    view.setProperty("epochMarksPending", true);
    QTimer::singleShot(60, &view, [&view] {
        view.setProperty("epochMarksPending", false);
        restore(view, true);
    });
}

void add_epoch_highlight_actions(QMenu& menu, WebContentView& view, WebView::ContextMenuRequest const& request)
{
    if (request.is_editable || !Watch::source(view, true).has_value())
        return;
    auto marks = plan(view);
    if (!marks.has_value())
        return;
    Target target(view);
    // macOS may select the word under a secondary click. A selection and
    // a saved highlight underneath the pointer can both be present.
    if (request.selected_text.has_value())
        add_menu_action(menu, "Highlight"sv, [target, text = *request.selected_text] { highlight(target, text); });
    if (marks->is_empty())
        return;
    QPointer<QAction> remove = add_menu_action(menu, "Remove highlight"sv);
    remove->setVisible(false);
    JsonObject hit;
    auto scale = view.device_pixel_ratio() * view.zoom_level();
    if (scale <= 0)
        return;
    hit.set("x"sv, qRound(request.widget_position.x() / scale));
    hit.set("y"sv, qRound(request.widget_position.y() / scale));
    auto* timer = new QTimer(&menu);
    timer->setSingleShot(true);
    timer->setObjectName("epochHighlightHit");
    timer->start(120);
    auto promise = view.request_epoch_page_tool(MUST(String::formatted("marks:{}", hit.serialized())));
    promise->when_resolved([target, remove, gate = QPointer { timer }](String const& id) {
        if (!gate || !gate->isActive())
            return;
        gate->start(0);
        if (!remove || !target.current() || id.bytes().size() != 32)
            return;
        QObject::connect(remove, &QAction::triggered, remove, [target, id] {
            if (!target.current())
                return;
            auto data = Watch::source(*target.view, true).release_value();
            data.set("id"sv, id);
            change(target, "highlights:remove"sv, move(data));
        });
        remove->setVisible(true);
    });
    auto* clear = menu.addMenu("Clear page highlights");
    add_menu_action(*clear, "Remove all highlights on this page"sv, [target] {
        if (target.current())
            change(target, "highlights:page"sv, Watch::source(*target.view, true).release_value());
    });
}

// Cocoa snapshots the actions as the menu opens. Allow the renderer to
// resolve an existing mark first, but never block on a busy document.
bool epoch_wait_for_highlight_menu(QPointer<QMenu>& shown, QMenu& menu, QPoint const& position)
{
    auto* gate = menu.findChild<QTimer*>("epochHighlightHit");
    if (!gate || !gate->isActive())
        return false;
    replace_context_menu(shown, menu);
    QObject::connect(gate, &QTimer::timeout, &menu, [&shown, &menu, position] {
        if (shown == &menu)
            execute_context_menu(menu, position);
    });
    return true;
}

void epoch_forget_highlights(URL::URL const& url, bool entire_site)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return;
    JsonObject query;
    if (entire_site) {
        query.set("site"sv, url.host()->registrable_domain().value_or(MUST(String::from_utf8(url.serialized_host()))));
        forget("highlights:site"sv, move(query));
    } else {
        query.set("url"sv, url.serialize());
        forget("highlights:page"sv, move(query));
    }
}

void epoch_clear_highlights(UnixDateTime since)
{
    JsonObject query;
    query.set("since"sv, since.milliseconds_since_epoch());
    forget("highlights:since"sv, move(query));
}

}
