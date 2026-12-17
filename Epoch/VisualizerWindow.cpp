/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Visualizer.h>
#include <Epoch/VisualizerWindow.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QEvent>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {
namespace Visuals {

bool audible(Tab& tab)
{
    if (!tab.is_loaded())
        return false;
    auto& view = tab.view();
    return view.is_private() == WebView::IsPrivate::No && !view.is_loading()
        && view.tab_indicator_visible(WebView::TabIndicator::PlayingAudio)
        && !view.tab_indicator_visible(WebView::TabIndicator::UsingCamera)
        && !view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone)
        && view.page_mute_state() == Web::HTML::MuteState::Unmuted
        && tab.url().scheme().is_one_of("http"sv, "https"sv) && !tab.url().includes_credentials()
        && tab.url().serialize().bytes().size() <= 4096;
}

JsonObject source_row(Tab& tab)
{
    JsonObject row;
    row.set("view"sv, tab.view().view_id());
    row.set("url"sv, tab.url().serialize());
    row.set("title"sv, ak_string_from_qstring(tab.title().left(400)));
    return row;
}

void visit(Tab& tab)
{
    if (auto* host = qobject_cast<BrowserWindow*>(tab.window()); host && host->tab_index(&tab) >= 0 && host->is_private() == WebView::IsPrivate::No) {
        host->activate_tab(host->tab_index(&tab));
        if (host->isMinimized())
            host->showNormal();
        host->raise();
        host->activateWindow();
    }
}

class Mini final : public QWidget {
public:
    Mini(BrowserWindow& window, Tab& source)
        : QWidget(&window, Qt::Window | Qt::WindowStaysOnTopHint)
        , m_source(&source)
    {
        setObjectName("epochMiniVisualizer");
        setWindowTitle("Epoch Next · Visualizer");
        setAttribute(Qt::WA_DeleteOnClose);
        if (window.testAttribute(Qt::WA_DontShowOnScreen))
            setAttribute(Qt::WA_DontShowOnScreen);
        setMinimumSize(298, 186);
        resize(440, 275);
        auto bounds = window.screen()->availableGeometry().adjusted(20, 40, -20, -20);
        move(bounds.right() - width(), bounds.bottom() - height());
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        WebContentViewInitialState state;
        state.maximum_frames_per_second = 24;
        state.is_tab = false;
        m_view = new WebContentView(this, {}, state);
        m_view->setAcceptDrops(false);
        m_view->setContextMenuPolicy(Qt::NoContextMenu);
        m_view->set_window_position({ x(), y() });
        m_view->set_window_size({ width(), height() });
        m_view->on_close = [this] { close(); };
        m_view->on_url_change = [this](URL::URL const& url) {
            if (url != URL::URL::about("blank"sv) && url != URL::URL::about("visualizer"sv))
                close();
        };
        layout->addWidget(m_view);
        connect(&source, &QObject::destroyed, this, &QWidget::close);
        connect(&source, &Tab::loading_changed, this, [this] {
            if (!m_source || !m_source->is_loaded() || m_source->view().is_loading())
                close();
        });
        connect(&source, &Tab::url_changed, this, [this, url = source.url()] {
            if (!m_source || m_source->url() != url)
                close();
        });
        new QShortcut(QKeySequence(Qt::Key_Escape), this, [this] { close(); });
    }

    Tab* source() const
    {
        return m_source && m_source->window() == parentWidget() ? m_source.data() : nullptr;
    }
    WebContentView& view() const { return *m_view; }

    virtual void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::WindowStateChange && m_view)
            m_view->set_system_visibility_state(isMinimized() || !isVisible() ? Web::HTML::VisibilityState::Hidden : Web::HTML::VisibilityState::Visible);
    }

private:
    QPointer<Tab> m_source;
    WebContentView* m_view {};
};

static QPointer<Mini> s_mini;

WebContentView* floating_view(u64 receiver)
{
    return s_mini && s_mini->view().view_id() == receiver ? &s_mini->view() : nullptr;
}

Tab* floating_source(u64 receiver)
{
    return floating_view(receiver) ? s_mini->source() : nullptr;
}

bool dismiss(u64 receiver)
{
    if (!floating_view(receiver))
        return false;
    QTimer::singleShot(0, s_mini, &QWidget::close);
    return true;
}

static void discard(u64 view, String const& ticket)
{
    JsonObject payload;
    payload.set("receiver"sv, view);
    payload.set("ticket"sv, ticket);
    (void)Epoch::answer("visualizer:discard"sv, move(payload));
}

static bool stage(WebContentView& destination, Tab* source, bool mini, Optional<String> design, Optional<u64> from)
{
    if (!destination.view_id() || destination.is_private() != WebView::IsPrivate::No || (source && !audible(*source)))
        return false;
    JsonObject payload;
    payload.set("receiver"sv, destination.view_id());
    payload.set("private"sv, false);
    payload.set("mini"sv, mini);
    if (source)
        payload.set("source"sv, source_row(*source));
    if (from.has_value())
        payload.set("from"sv, *from);
    if (design.has_value())
        payload.set("design"sv, design.release_value());
    auto result = Epoch::answer("visualizer:stage"sv, move(payload));
    if (!result.has_value() || !result->is_object() || !result->as_object().get_bool("ok"sv).value_or(false))
        return false;
    // A renderer that never finishes opening cannot retain a handoff.
    auto ticket = result->as_object().get_string("ticket"sv);
    if (!ticket.has_value())
        return false;
    auto* expiry = new QTimer(&destination);
    expiry->setSingleShot(true);
    QObject::connect(expiry, &QTimer::timeout, expiry, &QObject::deleteLater);
    QObject::connect(expiry, &QObject::destroyed, [id = destination.view_id(), ticket = *ticket] { discard(id, ticket); });
    expiry->start(15000);
    return true;
}

bool launch(BrowserWindow& window, Tab* source, bool mini, Optional<String> design, Optional<u64> from)
{
    if (window.is_private() != WebView::IsPrivate::No || !window.current_tab() || (source && (!audible(*source) || window.tab_index(source) < 0)))
        return false;
    auto url = URL::URL::about("visualizer"sv);
    if (mini) {
        if (!source)
            return false;
        auto* player = new Mini(window, *source);
        if (!stage(player->view(), source, true, move(design), from)) {
            player->deleteLater();
            return false;
        }
        if (s_mini) {
            player->setGeometry(s_mini->geometry());
            s_mini->close();
        }
        s_mini = player;
        player->show();
        player->view().load(url);
        player->view().setFocus();
        return true;
    }
    if (!source && !design.has_value() && window.activate_tab_with_url(url, URL::ExcludeFragment::Yes))
        return true;
    if (source && !from.has_value() && !design.has_value()) {
        for (int i = 0; i < window.tab_count(); ++i) {
            auto* tab = window.tab_at(i);
            if (tab && tab->is_loaded() && tab->url() == url && showing(tab->view().view_id(), source->view().view_id())) {
                visit(*tab);
                return true;
            }
        }
    }
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab || !tab->is_loaded() || tab->url() != url || tab->view().is_loading() || !can_reuse(tab->view().view_id()))
            continue;
        if (!stage(tab->view(), source, false, move(design), from))
            return false;
        visit(*tab);
        return deliver(tab->view().view_id());
    }
    auto& tab = window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    if ((source || design.has_value()) && !stage(tab.view(), source, false, move(design), from)) {
        window.close_tab_without_keeping_it(window.tab_index(&tab));
        return false;
    }
    tab.navigate(url);
    if (from.has_value())
        visit(tab);
    return true;
}

}

void visualize_tab(Tab& tab, bool mini)
{
    auto* window = qobject_cast<BrowserWindow*>(tab.window());
    if (window && window->current_tab() && !Visuals::launch(*window, &tab, mini, {}, {}))
        show_epoch_notice(window->view(), "Select a playing tab without microphone or camera use");
}

void open_epoch_visualizer(WebContentView& view, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    if (window->is_private() != WebView::IsPrivate::No)
        return show_epoch_notice(view, "Open the visualizer in a regular window");
    JsonObject payload;
    payload.set("private"sv, false);
    payload.set("input"sv, MUST(String::from_utf8(input)));
    auto data = Epoch::answer("visualizer:command"sv, move(payload));
    if (!data.has_value() || !data->is_object())
        return;
    auto const& command = data->as_object();
    if (!command.get_bool("ok"sv).value_or(false))
        return show_epoch_notice(view, qstring_from_ak_string(command.get_string("message"sv).value_or("Visualizer unavailable"_string)));
    auto* source = Visuals::audible(*window->current_tab()) ? window->current_tab() : nullptr;
    bool mini = command.get_bool("mini"sv).value_or(false);
    Optional<String> design;
    if (auto name = command.get_string("design"sv); name.has_value())
        design = *name;
    if (!Visuals::launch(*window, source, mini, move(design)))
        show_epoch_notice(view, "Start playback in this tab first");
}

void install_visualizer_shortcut(BrowserWindow& window)
{
    auto* key = new QShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_V), &window);
    key->setObjectName("epochVisualizerShortcut");
    QObject::connect(key, &QShortcut::activated, &window, [&window] {
        if (Visuals::s_mini && Visuals::s_mini->parentWidget() == &window) {
            Visuals::s_mini->close();
            return;
        }
        if (!window.current_tab())
            return;
        if (Visuals::audible(*window.current_tab()))
            return visualize_tab(*window.current_tab(), false);
        Tab* candidate {};
        for (int i = 0; i < window.tab_count(); ++i) {
            auto* tab = window.tab_at(i);
            if (Visuals::audible(*tab) && (!candidate || tab->property("epochVisited").toULongLong() > candidate->property("epochVisited").toULongLong()))
                candidate = tab;
        }
        if (candidate)
            visualize_tab(*candidate, false);
        else
            open_epoch_visualizer(window.view(), "/viz"sv);
    });
}

}
