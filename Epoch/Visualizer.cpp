/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/Spaces.h>
#include <Epoch/Visualizer.h>
#include <Epoch/VisualizerBridge.h>
#include <Epoch/VisualizerWindow.h>
#include <QApplication>
#include <QHash>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WebUIPage.h>

#include <QPointer>
#include <QTimer>

namespace Ladybird {

class VisualizerPage;
static QHash<u64, VisualizerPage*> s_viewers;
// The mixer deliberately exposes just one live spectrum. A newly selected
// source replaces the previous selection, even if its window is still visible.
static VisualizerPage* s_selected;

class VisualizerPage final : public WebUIPage
    , public Epoch::VisualizerBridge {
public:
    VisualizerPage(u64 id, WebView::IsPrivate is_private)
        : WebUIPage(id)
        , Epoch::VisualizerBridge(id, is_private == WebView::IsPrivate::Yes)
    {
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] {
            release_meter();
            levels_ready(m_frame, {});
        });
    }

    virtual ~VisualizerPage() override
    {
        if (s_viewers.value(m_owner_view) == this)
            s_viewers.remove(m_owner_view);
        release_meter(true);
    }

    bool reusable() const { return idle(); }
    bool showing(u64 view) const { return m_view_id == view && same_source(); }
    bool deliver() { return accept_launch(); }
    Visuals::PlaybackSnapshot playback() const { return { m_view_id, m_completed, m_session != 0 }; }
    virtual void received_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }

    virtual Optional<u64> receiver() override
    {
        auto id = epoch_owner_view_id(web_ui_id());
        if (id.has_value() && *id && (!m_owner_view || m_owner_view == *id)) {
            m_owner_view = *id;
            s_viewers.insert(*id, this);
            return *id;
        }
        return {};
    }

    virtual bool dismiss_mini() override { return Visuals::dismiss(m_owner_view); }
    virtual bool visit_source() override
    {
        if (!same_source())
            return false;
        Visuals::visit(*m_source);
        return true;
    }

    virtual bool move_player(bool mini, String const& design) override
    {
        if (!same_source() || !visible_and_audible() || mini == !!m_floating)
            return false;
        auto* host = qobject_cast<BrowserWindow*>(m_source->window());
        if (!host)
            return false;
        m_moving = true;
        auto launched = Visuals::launch(*host, m_source, mini, design, web_ui_id());
        m_moving = false;
        if (!launched)
            return false;
        if (mini)
            host->activate_tab(host->tab_index(m_source));
        else
            (void)dismiss_mini();
        return true;
    }

    virtual Optional<JsonObject> window_tabs() override
    {
        auto* window = regular_window_for_epoch_page(web_ui_id());
        if (!window)
            return {};
        JsonArray tabs;
        for (int i = 0; i < window->tab_count() && tabs.size() < 64; ++i) {
            auto* tab = window->tab_at(i);
            if (tab == window->current_tab() || !Visuals::audible(*tab))
                continue;
            tabs.must_append(Visuals::source_row(*tab));
        }
        JsonObject result;
        result.set("tabs"sv, move(tabs));
        return result;
    }

    virtual bool connect_tab(JsonObject const& choice) override
    {
        auto* floating = Visuals::floating_view(m_owner_view);
        auto* origin = floating ? Visuals::floating_source(m_owner_view) : nullptr;
        auto* window = origin ? qobject_cast<BrowserWindow*>(origin->window()) : regular_window_for_epoch_page(web_ui_id());
        if (!window || window->is_private() != WebView::IsPrivate::No || (floating && !origin))
            return false;
        for (int i = 0; i < window->tab_count(); ++i) {
            auto* tab = window->tab_at(i);
            if ((floating ? tab != origin : tab == window->current_tab()) || !Visuals::audible(*tab) || tab->view().view_id() != choice.get_integer<u64>("view"sv)
                || tab->url().serialize() != choice.get_string("url"sv))
                continue;
            if (s_selected && s_selected != this && !s_selected->m_moving) {
                (void)s_selected->dismiss_mini();
                s_selected->disconnect_source("Playback moved to another visualizer."_string);
            }
            s_selected = this;
            m_source = tab;
            m_floating = floating;
            m_receiver = floating ? nullptr : window->current_tab();
            m_receiver_id = m_owner_view;
            m_view_id = tab->view().view_id();
            m_address = tab->url().serialize();
            QObject::disconnect(m_loading);
            m_loading = QObject::connect(tab, &Tab::loading_changed, &m_timer, [this] {
                if (m_source && m_source->is_loaded() && m_source->view().is_loading()) {
                    disconnect_source("The source tab changed. Choose a playing tab again."_string);
                }
            });
            m_closed = QObject::connect(tab, &QObject::destroyed, &m_timer, [this] {
                if (HubConnection::the_if_connected())
                    disconnect_source("The source tab closed. Choose a playing tab again."_string);
            });
            return true;
        }
        return false;
    }

    // Remember both ends at selection. Checking these two QPointers again
    // avoids a synchronous Hub owner lookup in the steady-state frame loop.
    bool same_source() const
    {
        if (!m_source || !m_source->is_loaded() || m_source->view().view_id() != m_view_id
            || m_source->url().serialize() != m_address || m_source->view().is_loading())
            return false;
        if (m_floating)
            return Visuals::floating_source(m_receiver_id) == m_source.data();
        return m_receiver && m_receiver->is_loaded() && m_receiver->view().view_id() == m_receiver_id && m_receiver->window() == m_source->window();
    }
    bool visible_and_audible() const
    {
        if (m_floating)
            return m_floating->isVisible() && !m_floating->window()->isMinimized() && Visuals::audible(*m_source);
        auto* window = qobject_cast<BrowserWindow*>(m_receiver->window());
        return window && window->current_tab() == m_receiver.data() && !window->isMinimized() && m_receiver->isVisible()
            && window->is_private() == WebView::IsPrivate::No && Visuals::audible(*m_source);
    }

    virtual void request_levels(u64 frame, bool with_clock) override
    {
        auto* hub = HubConnection::the_if_connected();
        if (!hub || !same_source())
            return source_lost(frame);
        if (!visible_and_audible()) {
            release_meter();
            return levels_ready(frame, {});
        }
        static u64 next_session = 1;
        if (!m_session)
            m_session = next_session++;
        m_frame = frame;
        m_timer.start(850);
        m_pending = hub->request_epoch_spectrum(m_view_id, m_session, with_clock, [this, guard = QPointer<QTimer>(&m_timer), frame](ByteString data, Optional<u64> position_ms) {
            if (!guard || m_frame != frame)
                return;
            m_pending = 0;
            m_timer.stop();
            if (!same_source())
                return source_lost(frame);
            if (!visible_and_audible()) {
                release_meter();
                data = {};
            }
            if (data.length() == 72)
                ++m_completed;
            levels_ready(frame, move(data), position_ms);
        });
    }

    virtual void release_meter(bool forget_source = false) override
    {
        m_timer.stop();
        if (m_session) {
            if (auto* hub = HubConnection::the_if_connected())
                hub->stop_epoch_spectrum(m_view_id, m_session, m_pending);
        }
        m_pending = 0;
        m_session = 0;
        if (forget_source) {
            if (s_selected == this)
                s_selected = nullptr;
            QObject::disconnect(m_loading);
            QObject::disconnect(m_closed);
            m_source.clear();
            m_receiver.clear();
            m_floating.clear();
            m_address = {};
            m_view_id = 0;
            m_receiver_id = 0;
        }
    }

    QTimer m_timer;
    QPointer<Tab> m_source;
    QPointer<Tab> m_receiver;
    QPointer<WebContentView> m_floating;
    u64 m_owner_view { 0 };
    QMetaObject::Connection m_loading;
    QMetaObject::Connection m_closed;
    bool m_moving { false };
    String m_address;
    u64 m_receiver_id { 0 };
    u64 m_view_id { 0 };
    u64 m_session { 0 };
    u64 m_completed { 0 };
    u64 m_frame { 0 };
    u64 m_pending { 0 };
};

Visuals::PlaybackSnapshot Visuals::playback_for_testing(u64 receiver)
{
    auto* viewer = s_viewers.value(receiver);
    return viewer ? viewer->playback() : PlaybackSnapshot {};
}

bool Visuals::showing(u64 receiver, u64 source)
{
    auto* viewer = s_viewers.value(receiver);
    return viewer && viewer->showing(source);
}

bool Visuals::can_reuse(u64 receiver)
{
    auto* viewer = s_viewers.value(receiver);
    return viewer && viewer->reusable();
}

bool Visuals::deliver(u64 receiver)
{
    auto* viewer = s_viewers.value(receiver);
    return viewer && viewer->deliver();
}

void register_visualizer_page(WebUIPages& pages)
{
    pages.register_page("visualizer"_string, "Visualizer"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<VisualizerPage>(id, is_private);
    });
}

}
