/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/Memory.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>
#include <Epoch/Logins.h>
#include <LibCore/Promise.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/WebContentView.h>

#include <QMenu>
#include <QPointer>
#include <QShortcut>

namespace Ladybird {

static bool can_fill(WebContentView& view)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    return window && window == Application::the().active_window_if_any() && window->current_tab()
        && &window->view() == &view && view.isVisible() && !window->isMinimized() && !view.is_loading()
        && view.is_private() == WebView::IsPrivate::No && window->is_private() == WebView::IsPrivate::No
        && view.view_id() && view.web_content_pid() > 0
        && view.url().scheme().is_one_of("http"sv, "https"sv) && !view.url().includes_credentials();
}

static void offer_logins(WebContentView& view)
{
    auto temporary = Application::the().profile_is_temporary();
    auto url = view.url();
    auto page = url.serialize();
    auto found = Epoch::link_logins(page, temporary);
    if (auto message = found.get_string("message"sv); message.has_value()) {
        show_epoch_notice(view, qstring_from_ak_string(*message));
        return;
    }
    auto host = found.get_string("host"sv).value_or(String {});
    auto logins = found.get_array("logins"sv);
    if (!logins.has_value() || logins->is_empty()) {
        show_epoch_notice(view, QStringLiteral("No login saved in Epoch Browser for %1").arg(qstring_from_ak_string(host)));
        return;
    }
    QPointer<WebContentView> source(&view);
    // A pick fills only the same tab, address and renderer the menu was opened for.
    auto current = [source, url, pid = view.web_content_pid()] {
        return source && can_fill(*source) && source->web_content_pid() == pid && source->url() == url;
    };
    auto* menu = new QMenu(&view);
    menu->setObjectName("epochLoginMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->addSection(qstring_from_ak_string(host));
    for (auto const& row : logins->values()) {
        auto id = row.as_object().get_string("id"sv).value_or(String {});
        auto name = row.as_object().get_string("username"sv).value_or(String {});
        auto* action = menu->addAction(name.is_empty() ? QStringLiteral("No username") : qstring_from_ak_string(name));
        QObject::connect(action, &QAction::triggered, &view, [source, current, id, page, temporary] {
            if (!current())
                return;
            auto payload = Epoch::link_fill(id, page, temporary);
            if (payload.get_bool("ok"sv) != true) {
                show_epoch_notice(*source, qstring_from_ak_string(payload.get_string("message"sv).value_or(""_string)));
                return;
            }
            payload.remove("ok"sv);
            auto command = MUST(String::formatted("login:{}", payload.serialized()));
            payload = {};
            source->request_epoch_page_tool(move(command))->when_resolved([source](String const& result) {
                if (source && result == R"({"filled":"none"})"sv)
                    show_epoch_notice(*source, "No sign-in fields found on this page");
            });
        });
    }
    menu->popup(view.mapToGlobal(QPoint(50, 0)));
}

void show_epoch_logins(WebContentView& view)
{
    if (!can_fill(view)) {
        show_epoch_notice(view, view.is_private() == WebView::IsPrivate::Yes ? "Use this command in a regular window" : "Open a regular web page first");
        return;
    }
    auto temporary = Application::the().profile_is_temporary();
    auto status = Epoch::link_status(temporary);
    if (status.get_bool("on"sv) != true) {
        show_epoch_notice(view, "Turn on Epoch Browser logins in Epoch Next settings");
        return;
    }
    if (status.get_bool("unlocked"sv) == true)
        return offer_logins(view);
    QPointer<WebContentView> source(&view);
    Epoch::begin_link_unlock(temporary, false, Epoch::Keychain::read_other, [source, url = view.url()](JsonObject result) {
        if (!source || !can_fill(*source) || source->url() != url)
            return;
        if (result.get_bool("ok"sv) != true) {
            show_epoch_notice(*source, qstring_from_ak_string(result.get_string("message"sv).value_or("Epoch Browser’s logins could not be read"_string)));
            return;
        }
        offer_logins(*source);
    });
}

void install_epoch_logins_shortcut(BrowserWindow& window)
{
    auto* key = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backslash), &window);
    key->setObjectName("epochLoginShortcut");
    QObject::connect(key, &QShortcut::activated, &window, [&window] {
        if (window.current_tab())
            show_epoch_logins(window.view());
    });
}

}
