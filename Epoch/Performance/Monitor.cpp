/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/Epoch.h>
#include <Epoch/Performance/Performance.h>
#include <Epoch/Presentation.h>
#include <Epoch/TabSleep.h>
#include <LibCore/System.h>
#include <LibWebView/Settings.h>
#include <QApplication>
#include <QPointer>
#include <QTimer>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Performance {
namespace {

Source s_source;

JsonObject call(StringView method, JsonObject request = {})
{
    auto result = Epoch::answer(method, AK::move(request));
    if (result.has_value() && result->is_object())
        return result->as_object();
    return {};
}

int kind(WebView::ProcessType type)
{
    using enum WebView::ProcessType;
    switch (type) {
    case WebContent:
        return 0;
    case Compositor:
    case ImageDecoder:
        return 2;
    case MediaServer:
    case AudioServer:
    case CameraServer:
    case VideoDecoderServer:
    case WebRTCClient:
        return 3;
    case RequestServer:
        return 4;
    default:
        return 1;
    }
}

using Window = QPointer<BrowserWindow>;
QList<Window> regular_windows()
{
    QList<Window> windows;
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* host = qobject_cast<BrowserWindow*>(widget);
        if (host && host->is_private() == WebView::IsPrivate::No && host->current_tab())
            windows.append(host);
    }
    return windows;
}

// Reuse the process manager's measurement, including the UI process. Only
// counts and resource totals reach the panel. No location or page title is
// passed into the meter, including when a private window is open.
JsonObject measure(QList<Window> const& windows, bool automatic)
{
    JsonObject request;
    if (!s_source || !HubConnection::the_if_connected())
        return request;
    JsonArray rows;
    auto processes = s_source();
    for (auto const& process : processes) {
        JsonObject row;
        row.set("id"sv, process.child_id);
        row.set("kind"sv, kind(process.type));
        row.set("bytes"sv, process.memory_usage_bytes);
        row.set("cpu"sv, static_cast<double>(process.cpu_percent));
        if (automatic && process.is_private == WebView::IsPrivate::No && process.type == WebView::ProcessType::WebContent) {
            JsonArray views;
            for (auto const& tab : process.tabs)
                views.must_append(tab.page.view_id);
            row.set("shared"sv, !process.frames.is_empty());
            row.set("views"sv, AK::move(views));
        }
        rows.must_append(AK::move(row));
    }
    request.set("processes"sv, AK::move(rows));
    if (!automatic) {
        int loaded = 0;
        int asleep = 0;
        for (auto const& window : windows) {
            if (!window)
                continue;
            for (int i = 0; i < window->tab_count(); ++i) {
                if (window->tab_at(i)->is_loaded())
                    ++loaded;
                else
                    ++asleep;
            }
        }
        request.set("loaded"sv, loaded);
        request.set("asleep"sv, asleep);
        request.set("capacity"sv, Core::System::physical_memory_bytes());
    }
    return request;
}

struct Binding {
    Window host;
    SleepChoice choice;
};

class Budget final : public QTimer {
public:
    Budget()
        : QTimer(qApp)
    {
        setObjectName("epochMemoryBudget");
        setTimerType(Qt::PreciseTimer);
        connect(this, &QTimer::timeout, this, [this] { tick(); });
    }

    void reset(JsonObject const& settings)
    {
        stop();
        auto delay = settings.get_integer<int>("delay"sv).value_or(0);
        setInterval(delay);
        if (delay > 0)
            start();
    }

private:
    void tick()
    {
        auto windows = regular_windows();
        if (windows.isEmpty()) {
            stop();
            (void)call("performance:gap"sv);
            return;
        }
        for (auto const& window : windows) {
            if (!window || !window->can_change_tab_set() || epoch_presenting(*window)) {
                (void)call("performance:gap"sv);
                return;
            }
        }
        auto request = measure(windows, true);
        // Avoid any title, eligibility or address work below the target.
        if (call("performance:probe"sv, request).get_bool("high"sv) != true)
            return;
        JsonArray choices;
        QHash<u64, Binding> bindings;
        for (auto const& window : windows) {
            if (!window)
                continue;
            auto review = epoch_sleep_review(*window, false);
            for (auto const& choice : review.choices) {
                if (!window || choice.number > window->tab_count())
                    break;
                auto* tab = window->tab_at(choice.number - 1);
                if (!tab || !tab->is_loaded() || tab->view().view_id() != choice.view_id || tab->url().serialize() != choice.address)
                    continue;
                JsonObject row;
                row.set("view"sv, choice.view_id);
                row.set("visit"sv, static_cast<u64>(tab->property("epochVisited").toULongLong()));
                row.set("navigation"sv, static_cast<u64>(qHashMulti(QHashSeed::globalSeed(), tab->view().web_content_pid(), qstring_from_ak_string(choice.address))));
                choices.must_append(AK::move(row));
                bindings.insert(choice.view_id, { window, choice });
            }
        }
        request.set("choices"sv, AK::move(choices));
        auto plan = call("performance:tick"sv, AK::move(request));
        auto id = plan.get_integer<u64>("candidate"sv);
        if (!id.has_value())
            return;
        auto found = bindings.constFind(*id);
        if (found == bindings.constEnd() || !found->host || !found->host->can_change_tab_set() || epoch_presenting(*found->host))
            return;
        // Re-run the same native and Hub checks as a reviewed /sleep.
        // A stale request is dropped without choosing a replacement.
        Vector<SleepChoice> selected;
        selected.append(found->choice);
        request_epoch_sleep(*found->host, selected, false);
    }
};

QPointer<Budget> s_budget;

}

void install(Source source)
{
    s_source = source;
}

JsonObject configuration()
{
    JsonObject p;
    p.set("idle"sv, Application::settings().tab_settings().discard_hidden_tabs_after_minutes);
    return call("performance:read"sv, AK::move(p));
}

void schedule()
{
    if (!s_budget) {
        auto settings = configuration();
        s_budget = new Budget;
        s_budget->reset(settings);
    } else if (!s_budget->isActive() && s_budget->interval() > 0) {
        s_budget->reset(configuration());
    }
}

JsonObject sample()
{
    return call("performance:sample"sv, measure(regular_windows(), false));
}

JsonObject apply(u64 revision, u32 previous_idle, u32 idle, u32 goal)
{
    auto tabs = Application::settings().tab_settings();
    JsonObject request;
    request.set("initialIdle"sv, previous_idle);
    request.set("currentIdle"sv, tabs.discard_hidden_tabs_after_minutes);
    request.set("idle"sv, idle);
    request.set("revision"sv, revision);
    request.set("goal"sv, goal);
    auto result = call("performance:save"sv, AK::move(request));
    if (result.get_bool("ok"sv) == true) {
        if (idle != tabs.discard_hidden_tabs_after_minutes) {
            tabs.discard_hidden_tabs_after_minutes = idle;
            Application::settings().set_tab_settings(tabs);
        }
        if (s_budget)
            s_budget->reset(result);
        else
            schedule();
    }
    return result;
}

}
