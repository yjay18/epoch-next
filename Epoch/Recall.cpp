/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Epoch.h>
#include <Epoch/Recall.h>
#include <LibCore/Promise.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QEvent>
#include <QPointer>
#include <QTimer>

namespace Ladybird::Recall {

// Disk and CPU work belong to the Rust worker. Only poll a submitted job,
// including replies whose original dialog was closed in the meantime.
void poll(u64 ticket, Reply reply)
{
    QTimer::singleShot(16, qApp, [ticket, reply = move(reply)]() mutable {
        auto result = Epoch::answer("recall:poll"sv, JsonValue(ticket));
        if (result.has_value() && result->is_object()) {
            auto const& value = result->as_object();
            if (value.get_bool("pending"sv).value_or(false)) {
                poll(ticket, move(reply));
                return;
            }
            if (reply)
                reply(value);
        } else if (reply) {
            reply({});
        }
    });
}

void submit(JsonObject job, Reply reply)
{
    auto result = Epoch::answer("recall:submit"sv, move(job));
    auto ticket = result.has_value() && result->is_object() ? result->as_object().get_integer<u64>("ticket"sv).value_or(0) : 0;
    if (ticket)
        poll(ticket, move(reply));
    else if (reply)
        reply({});
}

static Tab* eligible_tab()
{
    auto* window = qobject_cast<BrowserWindow*>(QApplication::activeWindow());
    if (!window || window->isMinimized() || !window->isVisible() || window->is_private() == WebView::IsPrivate::Yes)
        return nullptr;
    auto* tab = window->current_tab();
    if (!tab || !tab->is_loaded() || tab->is_in_report_review() || tab->view().is_loading())
        return nullptr;
    auto& view = tab->view();
    if (!view.url().scheme().is_one_of("http"sv, "https"sv) || view.url().includes_credentials()
        || view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone))
        return nullptr;
    return tab;
}

static u64 generation(Tab& tab, JsonObject& page)
{
    auto url = tab.url().serialize();
    if (url.bytes().size() > 4096 || tab.title().size() > 1024)
        return 0;
    page.set("url"sv, move(url));
    page.set("title"sv, ak_string_from_qstring(tab.title()));
    auto result = Epoch::answer("recall:allowed"sv, page);
    return result.has_value() ? result->get_u64().value_or(0) : 0;
}

class Watcher final : public QObject {
public:
    Watcher()
        : QObject(qApp)
    {
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this] { read(); });
        qApp->installEventFilter(this);
        restart();
    }

    void restart()
    {
        ++m_epoch;
        m_timer.stop();
        m_tab = eligible_tab();
        if (m_tab)
            m_timer.start(20'000);
    }

private:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() == QEvent::ApplicationStateChange || ((event->type() == QEvent::WindowActivate || event->type() == QEvent::WindowDeactivate || event->type() == QEvent::WindowStateChange) && qobject_cast<BrowserWindow*>(object))) {
            ++m_epoch;
            m_timer.stop();
            m_tab.clear();
            // The window being activated may not have focus until the next event.
            QTimer::singleShot(0, this, [this] { restart(); });
        }
        return false;
    }

    void read()
    {
        if (!m_tab || m_tab != eligible_tab() || QGuiApplication::applicationState() != Qt::ApplicationActive)
            return;
        JsonObject page;
        auto policy = generation(*m_tab, page);
        if (!policy)
            return;
        auto& view = m_tab->view();
        view.request_epoch_article()->when_resolved([self = QPointer<Watcher>(this), epoch = m_epoch, policy, pid = view.web_content_pid(), url = view.url()](String const& capture) {
            if (!self || epoch != self->m_epoch || !self->m_tab || self->m_tab != eligible_tab()
                || QGuiApplication::applicationState() != Qt::ApplicationActive || capture.is_empty()
                || self->m_tab->view().web_content_pid() != pid || self->m_tab->url() != url)
                return;
            JsonObject job;
            if (generation(*self->m_tab, job) != policy)
                return;
            job.set("op"sv, "capture"sv);
            job.set("generation"sv, policy);
            job.set("capture"sv, capture);
            submit(move(job));
        });
    }

    QTimer m_timer;
    QPointer<Tab> m_tab;
    u64 m_epoch { 0 };
};

static QPointer<Watcher> s_watcher;

void watch(bool enabled)
{
    if (!enabled) {
        delete s_watcher.data();
    } else if (!s_watcher) {
        s_watcher = new Watcher;
    } else {
        s_watcher->restart();
    }
}

}

namespace Ladybird {

void epoch_recall_tab_changed(Tab& tab)
{
    if (!Recall::s_watcher)
        return;
    auto* window = qobject_cast<BrowserWindow*>(tab.window());
    if (window && window == QApplication::activeWindow() && window->current_tab() == &tab)
        Recall::s_watcher->restart();
}

}
