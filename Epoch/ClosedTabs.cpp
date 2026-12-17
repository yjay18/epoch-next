/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CloseReview.h>
#include <Epoch/ClosedTabs.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/SessionLayout.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <QApplication>
#include <QPointer>
#include <QTimer>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

namespace {

JsonObject entry(SessionTabId id, bool pinned, URL::URL const& url)
{
    JsonObject result;
    result.set("id"sv, id);
    result.set("pinned"sv, pinned);
    result.set("web"sv, url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials());
    return result;
}

Optional<JsonObject> capture(BrowserWindow& window, Vector<SessionTabId>& strip)
{
    if (!window.session_window_id().has_value() || window.is_private() == WebView::IsPrivate::Yes || window.tab_widget().tab_updates_deferred())
        return {};
    JsonArray tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab || !tab->session_tab_id().has_value())
            return {};
        auto id = *tab->session_tab_id();
        tabs.must_append(entry(id, tab->is_pinned(), tab->epoch_snapshot_url()));
        strip.append(id);
    }
    JsonObject input;
    input.set("private"sv, false);
    input.set("tabs"sv, move(tabs));
    input.set("groups"sv, epoch_group_slots(window));
    input.set("splits"sv, epoch_split_slots(window));
    if (auto space = window.property("epochSpaceRevision").toString(); !space.isEmpty())
        input.set("space"sv, ak_string_from_qstring(space));
    return input;
}

// The reviewed set is all or nothing. Ask only loaded pages that need to
// prompt, one at a time, before moving a single row in Ladybird's session.
class Review final : public QObject {
    struct Member {
        int position;
        QPointer<Tab> tab;
        URL::URL address;
        bool asked { false };
    };

public:
    Review(BrowserWindow& window, QList<bool> const& picked, Tab* survivor)
        : QObject(&window)
        , m_window(window)
        , m_original(window.current_tab())
        , m_survivor(survivor)
        , m_splits(epoch_split_slots(window).serialized())
    {
        setObjectName("epochClosingSelection");
        for (int i = 0; i < window.tab_count(); ++i) {
            auto* tab = window.tab_at(i);
            m_strip.append(tab);
            if (!picked[i])
                continue;
            m_members.append(Member { i, tab, tab->epoch_snapshot_url() });
            connect(tab, &Tab::url_changed, this, [this] { m_changed = true; });
            connect(tab, &Tab::loaded, this, [this] { m_changed = true; });
        }
        QTimer::singleShot(90'000, this, [this] { stop(); });
    }

    void next()
    {
        if (m_done)
            return;
        if (!valid())
            return stop();
        while (m_next < m_members.size()) {
            auto& member = m_members[m_next++];
            if (!member.tab->is_loaded() || !member.tab->view().needs_beforeunload_check())
                continue;
            member.asked = true;
            m_window.activate_tab(member.position);
            m_prompt = member.tab;
            member.tab->request_window_close_preflight([weak = QPointer<Review>(this)](bool allowed) {
                if (!weak || weak->m_done)
                    return;
                if (!allowed)
                    return weak->stop("Tabs kept open");
                QTimer::singleShot(0, weak, [weak] {
                    if (weak)
                        weak->next();
                });
            });
            return;
        }
        restore_active();
        if (!valid() || m_window.current_tab() != m_original)
            return stop();
        commit();
    }

private:
    bool valid() const
    {
        if (m_changed || !m_original || m_window.tab_count() != m_strip.size() || !m_window.can_change_tab_set()
            || epoch_presenting(m_window) || epoch_split_slots(m_window).serialized() != m_splits)
            return false;
        if (m_window.current_tab() != m_original && (!m_prompt || m_window.current_tab() != m_prompt))
            return false;
        for (int i = 0; i < m_strip.size(); ++i) {
            if (!m_strip[i] || m_window.tab_at(i) != m_strip[i])
                return false;
        }
        for (auto const& member : m_members) {
            if (!member.tab || member.tab->is_pinned() || (member.tab == m_original && !m_survivor)
                || member.tab == m_survivor || member.tab->epoch_snapshot_url() != member.address)
                return false;
        }
        return true;
    }

    void restore_active()
    {
        if (m_prompt && m_original && m_window.current_tab() == m_prompt) {
            if (auto index = m_window.tab_index(m_original); index >= 0)
                m_window.activate_tab(index);
        }
    }

    void stop(QString const& message = "Tabs changed. Nothing was closed.")
    {
        if (exchange(m_done, true))
            return;
        deleteLater();
        if (!m_window.can_change_tab_set())
            return;
        for (auto& member : m_members) {
            if (member.asked && member.tab && member.tab->window() == &m_window)
                member.tab->cancel_window_close_preflight();
        }
        restore_active();
        if (m_window.current_tab())
            show_epoch_notice(m_window.view(), message);
    }

    void commit()
    {
        for (auto const& member : m_members) {
            if (!member.asked && member.tab->is_loaded() && member.tab->view().needs_beforeunload_check())
                return stop();
        }
        // A strip selection may contain the active tab. Change focus only
        // after every Leave prompt. A cancelled review keeps the same page.
        if (m_survivor && m_survivor != m_original) {
            auto index = m_window.tab_index(m_survivor);
            if (index < 0)
                return stop();
            m_prompt = m_survivor;
            m_window.activate_tab(index);
            if (!valid() || m_window.current_tab() != m_survivor)
                return stop();
        }
        if (m_window.is_private() == WebView::IsPrivate::Yes)
            return finish();
        Vector<SessionTabId> strip;
        auto input = capture(m_window, strip);
        if (!input.has_value())
            return stop();
        JsonArray chosen;
        Vector<SessionTabId> selected;
        for (auto const& member : m_members) {
            selected.append(strip[member.position]);
            chosen.must_append(strip[member.position]);
        }
        input->set("selected"sv, move(chosen));
        auto plan = Epoch::answer("layout:archive"sv, input.release_value());
        if (!plan.has_value() || !plan->is_object() || !plan->as_object().has_string("record"sv))
            return stop();
        auto result = EpochClosedTabs::close(m_window.session(), *m_window.session_window_id(), strip, selected, *plan->as_object().get_string("record"sv));
        if (result.is_error()) {
            dbgln("Could not save closed tabs: {}", result.error());
            return stop("Couldn’t save the group of tabs. Nothing was closed.");
        }
        finish();
    }

    void finish()
    {
        m_done = true;
        deleteLater();
        // Clear all bindings first. A late view callback must not re-register
        // a tab or write to a row that was just moved into Recently Closed.
        for (auto& member : m_members)
            member.tab->clear_session_tab_id();
        {
            auto deferred = m_window.tab_widget().defer_tab_updates();
            for (auto& member : m_members.in_reverse()) {
                auto close = member.tab->prepare_for_window_close();
                close();
                m_window.close_tab_without_keeping_it(member.position);
            }
        }
        epoch_layout_changed(m_window);
    }

    BrowserWindow& m_window;
    QPointer<Tab> m_original;
    QPointer<Tab> m_survivor;
    QPointer<Tab> m_prompt;
    Vector<Member> m_members;
    QList<QPointer<Tab>> m_strip;
    String m_splits;
    size_t m_next { 0 };
    bool m_changed { false };
    bool m_done { false };
};

}

void close_epoch_selection(BrowserWindow& window, QList<bool> const& picked, Tab* survivor)
{
    if (!window.current_tab() || window.tab_count() != picked.size() || window.findChild<QObject*>("epochClosingSelection"))
        return;
    if (survivor && (window.tab_index(survivor) < 0 || picked[window.tab_index(survivor)]))
        return;
    if ((survivor || window.is_private() == WebView::IsPrivate::No) && picked.count(true) > 1) {
        (new Review(window, picked, survivor))->next();
        return;
    }
    // Private mode never supplies tab keys or group names to the archive.
    QList<QPointer<Tab>> tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        if (picked[i])
            tabs.append(window.tab_at(i));
    }
    auto host = QPointer<BrowserWindow>(&window);
    for (auto it = tabs.crbegin(); host && it != tabs.crend(); ++it) {
        auto* tab = it->data();
        if (!tab || tab->is_pinned() || tab == host->current_tab())
            continue;
        if (int slot = host->tab_index(tab); slot >= 0)
            host->request_to_close_tab(slot);
    }
}

bool EpochClosedTabs::reopen(SessionStore& store, Optional<SessionWindowId> requested, BrowserWindow* target, bool new_window, Present present)
{
    if (new_window || !target) {
        auto reopened = revive(store, requested);
        if (reopened.is_error()) {
            dbgln("Could not reopen the window: {}", reopened.error());
            if (target && target->current_tab())
                show_epoch_notice(target->view(), "The window is still in Recently Closed. Try again.");
            return true;
        }
        if (reopened.value().has_value()) {
            auto const& restored = reopened.value().value();
            auto& window = restore_epoch_window(restored);
            present(window, restored.geometry);
            Application::the().update_reopen_recently_closed_actions();
            return true;
        }
    }
    auto batch = preview(store, requested);
    if (!batch.has_value())
        return false;
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(widget);
        if (window && window->current_tab() && window->current_tab()->session_tab_id().has_value() && window->is_private() == WebView::IsPrivate::No && batch->source.has_value() && window->session_window_id() == batch->source) {
            target = window;
            break;
        }
    }
    if (!target)
        target = &Application::the().new_window({});
    auto& host = *target;
    auto fail = [&] {
        if (host.current_tab())
            show_epoch_notice(host.view(), "Couldn’t reopen the tabs. They’re still in Recently Closed.");
        return true;
    };
    Vector<SessionTabId> strip;
    auto input = capture(host, strip);
    if (!input.has_value() || !host.can_change_tab_set() || &store != &host.session())
        return fail();
    JsonArray returning;
    for (auto const& row : batch->tabs)
        returning.must_append(entry(row.tab_id, row.pinned, row.url));
    input->set("returning"sv, move(returning));
    input->set("original"sv, host.session_window_id() == batch->source);
    input->set("record"sv, batch->record);
    auto plan = Epoch::answer("layout:reopen"sv, input.release_value());
    if (!plan.has_value() || !plan->is_object())
        return fail();
    auto const& output = plan->as_object();
    auto slots_to_open = output.get_array("positions"sv);
    if (!slots_to_open.has_value() || !output.has_array("groups"sv) || !output.has_array("splits"sv) || !output.has_string("record"sv))
        return fail();
    Vector<int> positions;
    for (auto const& slot : slots_to_open->values())
        positions.append(slot.as_integer<int>());
    auto result = adopt(store, *host.session_window_id(), strip, *batch, positions, *output.get_string("record"sv));
    if (result.is_error()) {
        dbgln("Could not reopen closed tabs: {}", result.error());
        return fail();
    }
    {
        auto deferred = host.tab_widget().defer_tab_updates();
        for (size_t i = 0; i < positions.size(); ++i)
            host.create_restored_tab(batch->tabs[i], positions[i], host.current_tab() != nullptr);
    }
    host.activate_tab(positions.first());
    JsonArray pages;
    for (int i = 0; i < host.tab_count(); ++i) {
        auto url = host.tab_at(i)->epoch_snapshot_url();
        JsonObject page;
        page.set("url"sv, url.scheme().is_one_of("http"sv, "https"sv) ? url.origin().serialize() : String {});
        pages.must_append(move(page));
    }
    restore_epoch_splits(host, *output.get_array("splits"sv), pages);
    restore_epoch_groups(host, *output.get_array("groups"sv));
    if (auto* timer = host.findChild<QTimer*>("epochPendingLayout", Qt::FindDirectChildrenOnly))
        timer->setProperty("saved", qbytearray_from_ak_string(*output.get_string("record"sv)));
    epoch_layout_changed(host);
    Application::the().update_reopen_recently_closed_actions();
    if (host.isVisible())
        host.bring_to_front();
    return true;
}

}
