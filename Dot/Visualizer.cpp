/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <Dot/Spaces.h>
#include <Dot/Visualizer.h>
#include <Dot/VisualizerBridge.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebUIPage.h>

#include <QPointer>
#include <QTimer>

namespace Ladybird {

static bool audible(Tab& tab)
{
    if (!tab.is_loaded())
        return false;
    auto& view = tab.view();
    return view.is_private() == WebView::IsPrivate::No && !view.is_loading()
        && view.tab_indicator_visible(WebView::TabIndicator::PlayingAudio)
        && !view.tab_indicator_visible(WebView::TabIndicator::UsingCamera)
        && !view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone)
        && view.page_mute_state() == Web::HTML::MuteState::Unmuted
        && tab.url().scheme().is_one_of("http"sv, "https"sv) && !tab.url().includes_credentials();
}

class VisualizerPage final : public WebUIPage
    , public Dot::VisualizerBridge {
public:
    VisualizerPage(u64 id, WebView::IsPrivate is_private)
        : WebUIPage(id)
        , Dot::VisualizerBridge(id, is_private == WebView::IsPrivate::Yes)
    {
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] {
            release_meter();
            levels_ready(m_frame, {});
        });
    }

    virtual ~VisualizerPage() override { release_meter(true); }
    virtual void received_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }

    virtual Optional<JsonObject> window_tabs() override
    {
        auto* window = regular_window_for_dot_page(web_ui_id());
        if (!window)
            return {};
        JsonArray tabs;
        for (int i = 0; i < window->tab_count() && tabs.size() < 64; ++i) {
            auto* tab = window->tab_at(i);
            if (tab == window->current_tab() || !audible(*tab) || tab->url().serialize().bytes().size() > 4096)
                continue;
            JsonObject row;
            row.set("view"sv, tab->view().view_id());
            row.set("url"sv, tab->url().serialize());
            row.set("title"sv, ak_string_from_qstring(tab->title().left(400)));
            tabs.must_append(move(row));
        }
        JsonObject result;
        result.set("tabs"sv, move(tabs));
        return result;
    }

    virtual bool connect_tab(JsonObject const& choice) override
    {
        auto* window = regular_window_for_dot_page(web_ui_id());
        if (!window)
            return false;
        for (int i = 0; i < window->tab_count(); ++i) {
            auto* tab = window->tab_at(i);
            if (tab == window->current_tab() || !audible(*tab) || tab->view().view_id() != choice.get_integer<u64>("view"sv)
                || tab->url().serialize() != choice.get_string("url"sv))
                continue;
            m_source = tab;
            m_receiver = window->current_tab();
            m_receiver_id = m_receiver->view().view_id();
            m_view_id = tab->view().view_id();
            m_address = tab->url().serialize();
            QObject::disconnect(m_loading);
            m_loading = QObject::connect(tab, &Tab::loading_changed, &m_timer, [this] {
                if (m_source && m_source->is_loaded() && m_source->view().is_loading()) {
                    m_source.clear();
                    release_meter();
                    source_lost(m_frame);
                }
            });
            return true;
        }
        return false;
    }

    // Remember both ends at selection. Checking these two QPointers again
    // avoids a synchronous Hub owner lookup in the steady-state frame loop.
    bool same_source() const
    {
        return m_receiver && m_receiver->is_loaded() && m_receiver->view().view_id() == m_receiver_id
            && m_source && m_source->is_loaded() && m_receiver->window() == m_source->window()
            && m_source->view().view_id() == m_view_id && m_source->url().serialize() == m_address
            && !m_source->view().is_loading();
    }
    bool visible_and_audible() const
    {
        auto* window = qobject_cast<BrowserWindow*>(m_receiver->window());
        return window && window->current_tab() == m_receiver.data() && !window->isMinimized() && m_receiver->isVisible()
            && window->is_private() == WebView::IsPrivate::No && audible(*m_source);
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
        m_pending = hub->request_dot_spectrum(m_view_id, m_session, with_clock, [this, guard = QPointer<QTimer>(&m_timer), frame](ByteString data, Optional<u64> position_ms) {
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
            levels_ready(frame, move(data), position_ms);
        });
    }

    virtual void release_meter(bool forget_source = false) override
    {
        m_timer.stop();
        if (m_session) {
            if (auto* hub = HubConnection::the_if_connected())
                hub->stop_dot_spectrum(m_view_id, m_session, m_pending);
        }
        m_pending = 0;
        m_session = 0;
        if (forget_source) {
            QObject::disconnect(m_loading);
            m_source.clear();
            m_receiver.clear();
            m_address = {};
            m_view_id = 0;
            m_receiver_id = 0;
        }
    }

    QTimer m_timer;
    QPointer<Tab> m_source;
    QPointer<Tab> m_receiver;
    QMetaObject::Connection m_loading;
    String m_address;
    u64 m_receiver_id { 0 };
    u64 m_view_id { 0 };
    u64 m_session { 0 };
    u64 m_frame { 0 };
    u64 m_pending { 0 };
};

void register_visualizer_page(WebUIPages& pages)
{
    pages.register_page("visualizer"_string, "Visualizer"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<VisualizerPage>(id, is_private);
    });
}

}
