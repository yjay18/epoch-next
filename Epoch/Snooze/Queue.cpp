/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "Queue.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/SplitView.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <LibWebView/SessionHistory.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QPointer>
#include <QTimer>

namespace Ladybird::Snooze {

QString text(JsonObject const& data, StringView name)
{
    return qstring_from_ak_string(data.get_string(name).value_or(String {}));
}

JsonObject request(StringView method, JsonObject data)
{
    auto reply = Epoch::answer(method, move(data));
    if (reply.has_value() && reply->is_object())
        return reply->as_object();
    return {};
}

bool available(BrowserWindow const& host)
{
    return host.is_private() == WebView::IsPrivate::No && host.current_tab()
        && host.can_change_tab_set() && !epoch_presenting(host);
}

bool can_snooze(Tab& tab)
{
    auto* host = qobject_cast<BrowserWindow*>(tab.window());
    if (!host || !available(*host) || host->tab_index(&tab) < 0 || tab.is_pinned() || epoch_has_split(tab)
        || tab.needs_attention() || tab.is_loading() || tab.is_in_report_review() || tab.location_edit_with_parked_editing())
        return false;
    auto url = tab.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials() || url.serialize().bytes().size() > 4096)
        return false;
    if (!tab.is_loaded())
        return tab.has_deferred_url_only();
    return !tab.view().is_loading() && tab.view().is_private() == WebView::IsPrivate::No;
}

namespace {

bool regular_navigation(Tab& tab)
{
    if (!tab.is_loaded())
        return tab.has_deferred_url_only();
    // Never turn a form submission or navigation with a body into a normal GET.
    auto snapshot = tab.view().session_history_snapshot();
    if (snapshot.current_used_step_index >= snapshot.used_steps.size())
        return false;
    auto step = snapshot.used_steps[snapshot.current_used_step_index];
    auto current = snapshot.entries.last_matching([&](auto const& entry) { return entry.step <= step; });
    return current.has_value() && current->document_state.resource.has<Empty>() && current->url == tab.url();
}

// One in-flight operation belongs to the exact tab the owner picked. The
// native close preflight must complete before we can persist a reminder.
class Pending final : public QObject {
public:
    Pending(Tab& tab, JsonObject plan)
        : QObject(&tab)
        , m_tab(tab)
        , m_window(qobject_cast<BrowserWindow*>(tab.window()))
        , m_address(tab.url())
        , m_loaded(tab.is_loaded())
        , m_plan(move(plan))
    {
        setObjectName("epochPendingSnooze");
        connect(&tab, &Tab::url_changed, this, [this] { fail(); });
        connect(&tab, &Tab::loading_changed, this, [this] { fail(); });
    }

    void begin()
    {
        if (!valid() || !regular_navigation(m_tab))
            return fail();
        if (!m_loaded)
            return save();
        m_preflight = true;
        m_tab.request_window_close_preflight([weak = QPointer<Pending>(this)](bool allowed) {
            if (!weak || weak->m_done)
                return;
            if (!allowed || !weak->valid())
                return weak->fail(allowed ? "The tab changed. It stayed open." : "Tab kept open");
            weak->check_document();
        });
    }

private:
    bool valid() const
    {
        return !m_done && m_window && m_window == m_tab.window() && m_loaded == m_tab.is_loaded() && can_snooze(m_tab) && m_address == m_tab.url();
    }

    void check_document()
    {
        // The Hub checks edits and active media around the renderer's
        // no-text check for sensitive fields, bound to this document.
        QTimer::singleShot(6500, this, [this] { fail(); });
        auto pending = m_tab.view().request_epoch_page_tool("snooze"_string);
        pending->when_rejected([weak = QPointer<Pending>(this)](Error const&) {
            if (weak)
                weak->fail();
        });
        pending->when_resolved([weak = QPointer<Pending>(this)](String const& message) {
            if (!weak || weak->m_done)
                return;
            auto document = JsonValue::from_string(message);
            if (document.is_error() || !document.value().is_object()
                || document.value().as_object().get_bool("sensitive"sv) != false
                || document.value().as_object().get_string("url"sv) != weak->m_address.serialize())
                return weak->fail("Tab kept open. Check for edits, sensitive fields or active media.");
            weak->save();
        });
    }

    void fail(QString const& message = "The tab changed or isn’t ready. It stayed open.")
    {
        if (m_done)
            return;
        m_done = true;
        if (m_window && available(*m_window)) {
            if (m_preflight && m_window == m_tab.window())
                m_tab.cancel_window_close_preflight();
            show_epoch_notice(m_window->view(), message);
        }
        deleteLater();
    }

    void save()
    {
        if (!valid() || !regular_navigation(m_tab))
            return fail();
        m_plan.set("url"sv, m_address.serialize());
        m_plan.set("title"sv, ak_string_from_qstring(m_tab.title().left(1024)));
        m_plan.set("space"sv, ak_string_from_qstring(m_window->property("epochSpaceId").toString()));
        m_plan.set("private"sv, false);
        m_plan.set("safe"sv, true);
        auto result = request("snooze:add"sv, move(m_plan));
        if (result.get_bool("ok"sv) != true)
            return fail(result.has("error"sv) ? text(result, "error"sv) : QStringLiteral("Couldn’t save this reminder. The tab stayed open."));
        m_done = true;
        // A one-tab window stays open on local Home. No owner-specified
        // remote startup URL is needed to schedule a return.
        if (m_window->tab_count() == 1)
            m_window->create_deferred_tab(URL::URL::about("newtab"sv), BrowserWindow::TabLocation::end(), "Home");
        auto close = m_tab.prepare_for_window_close();
        close();
        m_window->close_tab_without_keeping_it(m_window->tab_index(&m_tab));
        schedule();
        if (m_window && available(*m_window))
            show_epoch_notice(m_window->view(), QStringLiteral("Snoozed until %1").arg(text(result, "when"sv)));
        deleteLater();
    }

    Tab& m_tab;
    QPointer<BrowserWindow> m_window;
    URL::URL m_address;
    bool m_loaded;
    JsonObject m_plan;
    bool m_preflight { false };
    bool m_done { false };
};

BrowserWindow* target(QString const& space, BrowserWindow* preferred)
{
    auto* fallback = preferred && available(*preferred) ? preferred : nullptr;
    for (auto* object : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(object);
        if (!window || window->is_private() == WebView::IsPrivate::Yes || !window->current_tab())
            continue;
        if (!space.isEmpty() && window->property("epochSpaceId").toString() == space)
            return available(*window) ? window : nullptr;
        if (!fallback && available(*window))
            fallback = window;
    }
    return fallback;
}

Tab* deliver(JsonObject const& item, BrowserWindow* preferred)
{
    auto* host = target(text(item, "space"sv), preferred);
    if (!host)
        return nullptr;
    auto address = item.get_string("url"sv);
    if (!address.has_value())
        return nullptr;
    auto url = URL::Parser::basic_parse(*address);
    if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv) || url->includes_credentials() || url->serialize() != *address)
        return nullptr;
    for (int i = 0; i < host->tab_count(); ++i) {
        auto* tab = host->tab_at(i);
        if (tab->epoch_snapshot_url() == *url)
            return tab;
    }
    if (host->tab_count() >= 2048)
        return nullptr;
    auto& tab = host->create_deferred_tab(url.release_value(), BrowserWindow::TabLocation::end(), text(item, "title"sv));
    return tab.is_loaded() ? nullptr : &tab;
}

JsonObject receipt(JsonObject const& item)
{
    JsonObject ref;
    ref.set("id"sv, item.get_string("id"sv).value());
    ref.set("revision"sv, item.get_string("revision"sv).value());
    return ref;
}

JsonObject acknowledge(JsonArray items)
{
    JsonObject report;
    report.set("items"sv, move(items));
    return request("snooze:delivered"sv, move(report));
}

// This timer belongs to the native profile. It does no work with an
// empty queue. Waking a computer can advance wall time past a deadline.
class Alarm final : public QObject {
public:
    Alarm()
        : QObject(qApp)
    {
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { deliver_due(); });
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive && m_timer.isActive())
                soon();
        });
    }
    void soon()
    {
        if (!m_timer.isActive() || m_timer.remainingTime() > 450)
            m_timer.start(450);
    }

private:
    void deliver_due()
    {
        // A private-only session must not even read the regular list. The
        // next regular window arms the timer again when its menu is built.
        bool regular = false;
        for (auto* object : QApplication::topLevelWidgets()) {
            if (auto* window = qobject_cast<BrowserWindow*>(object); window && window->is_private() == WebView::IsPrivate::No && window->current_tab()) {
                regular = true;
                break;
            }
        }
        if (!regular)
            return;
        auto result = request("snooze:due"sv, {});
        auto list = result.get_array("items"sv);
        if (!list.has_value())
            return;
        if (list->is_empty()) {
            if (auto delay = result.get_integer<int>("delay"sv); delay.has_value())
                m_timer.start(qMax(10, *delay));
            return;
        }
        JsonArray done;
        bool retry = false;
        for (auto const& item : list->values()) {
            if (deliver(item.as_object(), Application::the().active_window_if_any()))
                done.must_append(receipt(item.as_object()));
            else
                retry = true;
        }
        if (!done.is_empty()) {
            auto recorded = acknowledge(move(done));
            if (recorded.get_bool("ok"sv) == true) {
                if (auto delay = recorded.get_integer<int>("delay"sv); delay.has_value())
                    m_timer.start(qMax(100, *delay));
                if (!retry)
                    return;
            }
        }
        // No regular window, a close in progress or a failed disk write.
        // Leave the reminders intact. A new window also prompts a check.
        m_timer.start(60000);
    }

    QTimer m_timer;
};

}

void close_later(Tab& tab, JsonObject plan)
{
    if (tab.findChild<QObject*>("epochPendingSnooze"))
        return;
    auto* pending = new Pending(tab, move(plan));
    pending->begin();
}

bool open_now(BrowserWindow& owner, JsonObject const& ref)
{
    if (!available(owner))
        return false;
    auto result = request("snooze:now"sv, ref);
    auto item = result.get_object("item"sv);
    if (!item.has_value())
        return false;
    auto* tab = deliver(*item, &owner);
    if (!tab)
        return false;
    JsonArray done;
    done.must_append(receipt(*item));
    auto recorded = acknowledge(move(done));
    schedule();
    if (recorded.get_bool("ok"sv) != true)
        return false;
    auto& host = *qobject_cast<BrowserWindow*>(tab->window());
    host.activate_tab(host.tab_index(tab));
    if (&host != &owner && QGuiApplication::platformName() != "offscreen") {
        if (host.isMinimized())
            host.showNormal();
        host.raise();
        host.activateWindow();
    }
    return true;
}

void schedule()
{
    static QPointer<Alarm> alarm;
    if (!alarm)
        alarm = new Alarm;
    alarm->soon();
}

}
