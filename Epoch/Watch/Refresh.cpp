/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Epoch.h>
#include <Epoch/Spaces.h>
#include <Epoch/Watch/Source.h>
#include <Epoch/Watch/Watch.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <QApplication>
#include <QPointer>
#include <QTimer>

namespace Ladybird::Watch {

namespace {

// No navigation, background page creation or forced wake. Only Check now or a
// due owner-configured watch can initiate an element read. One timer covers
// the whole profile and has no periodic wake-up when all watches are idle.
class Coordinator final : public QObject {
public:
    Coordinator()
        : QObject(qApp)
    {
        m_timer.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] { due(); });
        m_token = Epoch::register_page_sender([this](auto const& event, JsonValue const& message) {
            if (event == "epoch:event"sv && message.is_object() && message.as_object().get_string("event"sv) == "dashboard:changed"sv)
                schedule_soon();
        });
    }

    ~Coordinator() override { Epoch::unregister_page_sender(m_token); }

    void schedule_soon() { m_timer.start(500); }

    void check(JsonObject const& job)
    {
        auto url = job.get_string("url"sv);
        auto token = job.get_string("token"sv);
        auto locator = job.get_object("locator"sv);
        if (!url.has_value() || !token.has_value() || !locator.has_value())
            return;
        WebContentView* match = nullptr;
        for (auto* object : QApplication::topLevelWidgets()) {
            auto* host = qobject_cast<BrowserWindow*>(object);
            if (!host || host->is_private() == WebView::IsPrivate::Yes)
                continue;
            for (int i = 0; i < host->tab_count(); ++i) {
                auto* tab = host->tab_at(i);
                if (!tab || !tab->is_loaded() || tab->is_in_report_review() || tab->url().serialize() != *url)
                    continue;
                if (match)
                    return finish(*token, "multiple"_string);
                match = &tab->view();
            }
        }
        if (!match)
            return finish(*token, "closed"_string);
        auto page = source(*match, false);
        if (!page.has_value() || page->get_string("url"sv) != *url)
            return finish(*token, "blocked"_string);
        page->set("input"sv, "/watch"_string);
        auto allowed = Epoch::answer("dashboard:watchStart"sv, page.release_value());
        if (!allowed.has_value() || !allowed->is_object() || allowed->as_object().get_bool("ok"sv) != true)
            return finish(*token, "blocked"_string);

        auto* timeout = new QTimer(this);
        timeout->setSingleShot(true);
        connect(timeout, &QTimer::timeout, this, [this, timeout, token = *token] {
            timeout->deleteLater();
            finish(token, "lost"_string);
        });
        timeout->start(7500);
        JsonObject query;
        query.set("mode"sv, "check"_string);
        query.set("locator"sv, *locator);
        auto command = MUST(String::formatted("watch:{}", query.serialized()));
        auto consume = [this, pending = QPointer<QTimer>(timeout), target = QPointer<WebContentView>(match), token = *token, address = *url, pid = match->web_content_pid()](String const& result) {
            if (!pending || !pending->isActive())
                return;
            pending->stop();
            pending->deleteLater();
            if (!target || target->web_content_pid() != pid || target->url().serialize() != address)
                return finish(token, "closed"_string);
            auto checked = source(*target, false);
            if (!checked.has_value())
                return finish(token, "blocked"_string);
            auto raw = JsonValue::from_string(result);
            if (raw.is_error() || !raw.value().is_object() || !raw.value().as_object().has_string("value"sv))
                return finish(token, "lost"_string);
            JsonObject response;
            response.set("token"sv, token);
            response.set("page"sv, checked.release_value());
            response.set("reading"sv, raw.release_value());
            complete(AK::move(response));
        };
        match->request_epoch_page_tool(AK::move(command))->when_resolved(AK::move(consume));
    }

private:
    void due()
    {
        bool regular = false;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* host = qobject_cast<BrowserWindow*>(widget);
            if (host && host->isVisible() && host->is_private() == WebView::IsPrivate::No && host->current_tab()) {
                if (epoch_presenting(*host)) {
                    // Reconsider after the presentation, without marking a
                    // watch as missing just because the slide was covered.
                    m_timer.start(60000);
                    return;
                }
                regular = true;
            }
        }
        if (!regular)
            return;
        auto plan = Epoch::answer("dashboard:watchDue"sv, JsonObject {});
        if (!plan.has_value() || !plan->is_object() || plan->as_object().get_bool("ok"sv) != true)
            return;
        if (auto job = plan->as_object().get_object("job"sv); job.has_value()) {
            check(*job);
        } else if (auto wait = plan->as_object().get_integer<int>("wait"sv); wait.has_value()) {
            m_timer.start(qBound(250, *wait, 86400000));
        }
    }

    void finish(String const& token, String failure)
    {
        JsonObject response;
        response.set("token"sv, token);
        response.set("failure"sv, AK::move(failure));
        complete(AK::move(response));
    }

    void complete(JsonObject response)
    {
        auto result = Epoch::answer("dashboard:watchFinish"sv, AK::move(response));
        if (result.has_value() && result->is_object() && result->as_object().get_bool("ok"sv) == true)
            schedule_soon();
        else
            m_timer.start(60000);
    }

    QTimer m_timer;
    u64 m_token { 0 };
};

Coordinator& coordinator()
{
    static QPointer<Coordinator> current;
    if (!current)
        current = new Coordinator;
    return *current;
}

}

void schedule()
{
    coordinator().schedule_soon();
}

bool command(u64 page, StringView method, JsonObject const& data)
{
    auto* window = regular_window_for_epoch_page(page);
    if (!window || window->view().url().serialize_path() != "dashboard"sv || epoch_presenting(*window))
        return false;
    auto open = method == "dashboard:watchOpen"sv;
    if (!open && method != "dashboard:watchCheck"sv)
        return false;
    auto plan = Epoch::answer(open ? "dashboard:watchTarget"sv : "dashboard:watchFetch"sv, data);
    if (!plan.has_value() || !plan->is_object() || plan->as_object().get_bool("ok"sv) != true)
        return false;
    if (open) {
        auto url = URL::Parser::basic_parse(plan->as_object().get_string("url"sv).value_or(String {}));
        if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv) || url->includes_credentials())
            return false;
        // Prefer a live source in another regular window to waking a second
        // copy in this one. Creating duplicates would prevent the next check.
        auto windows = QApplication::topLevelWidgets();
        windows.removeAll(window);
        windows.prepend(window);
        for (auto loaded : { true, false }) {
            for (auto* object : windows) {
                auto* host = qobject_cast<BrowserWindow*>(object);
                if (!host || !host->isVisible() || host->is_private() == WebView::IsPrivate::Yes || epoch_presenting(*host))
                    continue;
                for (int i = 0; i < host->tab_count(); ++i) {
                    auto* tab = host->tab_at(i);
                    if (!tab || tab->is_loaded() != loaded || !tab->url().equals(*url))
                        continue;
                    host->activate_tab(i);
                    if (host != window) {
                        if (host->isMinimized())
                            host->showNormal();
                        host->raise();
                        host->activateWindow();
                    }
                    return true;
                }
            }
        }
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        return true;
    }
    auto job = plan->as_object().get_object("job"sv);
    if (!job.has_value())
        return false;
    coordinator().check(*job);
    return true;
}

}
