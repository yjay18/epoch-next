/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <LibWebView/NotificationBackend.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/HubConnection.h>

namespace Ladybird {

// The platform objects stay in the UI process. The Rust session knows only
// their IDs and lengths and releases them when the last window finishes.
static HashMap<u64, WebView::PlatformNotification> held_notifications;

void epoch_show_notification(WebView::NotificationBackend& backend, WebView::PlatformNotification notice)
{
    JsonObject query;
    query.set("id"sv, notice.id);
    if (notice.replaces.has_value())
        query.set("replaces"sv, *notice.replaces);
    auto const& data = notice.data;
    query.set("text"sv, data.title.length_in_code_units() + data.body.length_in_code_units()
        + data.tag.length_in_code_units() + data.language.length_in_code_units() + notice.attribution.bytes().size());
    auto answer = Epoch::answer("present:notify"sv, move(query));
    if (!answer.has_value() || !answer->is_object()) {
        backend.on_failed(notice.id);
        return;
    }
    auto const& decision = answer->as_object();
    if (!decision.get_bool("hold"sv).value_or(true)) {
        backend.show(notice);
        return;
    }
    if (auto old = decision.get_integer<u64>("replaced"sv); old.has_value())
        held_notifications.remove(*old);
    else if (notice.replaces.has_value())
        backend.close(*notice.replaces);
    // NotificationManager has already retired the earlier page notification.
    notice.replaces.clear();
    if (decision.get_bool("reject"sv).value_or(true)) {
        backend.on_failed(notice.id);
        return;
    }
    auto id = notice.id;
    held_notifications.set(id, move(notice));
}

void epoch_close_notification(WebView::NotificationBackend& backend, u64 id)
{
    if (!held_notifications.remove(id)) {
        backend.close(id);
        return;
    }
    JsonObject query;
    query.set("id"sv, id);
    (void)Epoch::answer("present:withdraw"sv, move(query));
    backend.on_closed(id, WebView::NotificationBackend::ByUser::No);
}

void epoch_finish_presentation(String const& session, WebView::NotificationBackend* backend)
{
    JsonObject query;
    query.set("session"sv, session);
    auto result = Epoch::answer("present:end"sv, move(query));
    if (!result.has_value() || !result->is_object())
        return;
    auto release = result->as_object().get_array("release"sv);
    if (!release.has_value())
        return;
    for (auto const& id : release->values()) {
        auto notice = held_notifications.take(id.get_integer<u64>().value());
        if (!notice.has_value())
            continue;
        if (!backend && !QCoreApplication::closingDown() && HubConnection::the_if_connected())
            backend = &Application::the().notification_backend();
        if (backend)
            backend->show(*notice);
    }
}

}
