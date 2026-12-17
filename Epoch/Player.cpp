/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Captions/Panel.h>
#include <Epoch/Epoch.h>
#include <Epoch/Player.h>
#include <Epoch/PlayerControls.h>
#include <Epoch/TabVolume.h>
#include <Epoch/Visualizer.h>
#include <LibWebCommon/HTML/MuteState.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QMenu>
#include <QPointer>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

namespace PlayerUI {

static QString field(JsonObject const& data, StringView key)
{
    return qstring_from_ak_string(data.get_string(key).value_or(String {}));
}

struct Binding {
    QPointer<Tab> tab;
    u64 view;
    URL::URL address;

    bool valid(BrowserWindow* owner) const
    {
        if (!owner || owner->is_private() == WebView::IsPrivate::Yes || !tab || !tab->is_loaded() || owner->tab_index(tab) < 0)
            return false;
        auto& current = tab->view();
        return current.view_id() == view && current.url() == address
            && !current.tab_indicator_visible(WebView::TabIndicator::UsingCamera)
            && !current.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone);
    }
};

struct Row {
    Binding target;
    JsonObject card;
};

// The sidebar and floating player share one implementation. The sidebar is
// dormant until a tab plays. Only a visible panel schedules another update.
class Panel final : public QWidget {
public:
    Panel(BrowserWindow& host, QWidget& parent, bool compact)
        : QWidget(&parent)
        , m_owner(&host)
        , m_compact(compact)
    {
        setObjectName(compact ? "epochSidebarPlayer" : "epochPlayerPanel");
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        auto* layout = new QVBoxLayout(this);
        auto inset = compact ? 10 : 18;
        layout->setContentsMargins(inset, inset, inset, compact ? 8 : 13);
        layout->setSpacing(compact ? 4 : 9);
        auto* header = new QHBoxLayout;
        header->setSpacing(compact ? 6 : 12);
        header->addWidget(new Sleeve(compact ? 32 : 54));
        auto* caption = new QVBoxLayout;
        caption->setSpacing(compact ? 0 : 1);
        m_title = new Line(compact ? 12 : 16, QFont::DemiBold);
        m_title->setObjectName("epochPlayerTitle");
        m_artist = new Line(compact ? 11 : 13, QFont::Normal);
        m_artist->setObjectName("epochPlayerArtist");
        m_site = new Line(11, QFont::Medium);
        m_site->setVisible(!compact);
        caption->addWidget(m_title);
        caption->addWidget(m_artist);
        caption->addWidget(m_site);
        header->addLayout(caption, 1);
        m_pick = new Button(Symbol::Choose, "epochPlayerChoose", "Choose a playing tab", compact ? 22 : 28);
        connect(m_pick, &QAbstractButton::clicked, this, [this] { choose_source(); });
        header->addWidget(m_pick);
        layout->addLayout(header);
        auto* progress = new QHBoxLayout;
        progress->setSpacing(6);
        m_elapsed = new QLabel;
        m_elapsed->setObjectName("epochPlayerElapsed");
        m_duration = new QLabel;
        m_duration->setObjectName("epochPlayerDuration");
        for (auto* label : { m_elapsed, m_duration }) {
            label->setTextFormat(Qt::PlainText);
            auto font = this->font();
            font.setPixelSize(11);
            label->setFont(font);
        }
        m_seek = new SeekBar;
        connect(m_seek, &QSlider::sliderPressed, this, [this] { m_gesture = key(); });
        connect(m_seek, &QSlider::valueChanged, this, [this](int value) {
            if (m_gesture.isEmpty() || m_gesture == key())
                perform("seek"sv, value);
            m_gesture.clear();
        });
        connect(m_seek, &QSlider::sliderReleased, this, [this] {
            QTimer::singleShot(0, this, [this] { m_gesture.clear(); });
        });
        progress->addWidget(m_elapsed);
        progress->addWidget(m_seek, 1);
        progress->addWidget(m_duration);
        layout->addLayout(progress);

        auto* controls = new QHBoxLayout;
        controls->setSpacing(0);
        auto add = [&](Symbol glyph, QString const& name, QString const& hint, StringView action, int size) {
            auto* control = new Button(glyph, name, hint, size);
            connect(control, &QAbstractButton::pressed, this, [this, control] { control->setProperty("pressKey", key()); });
            connect(control, &QAbstractButton::clicked, this, [this, control, action] {
                if (control->property("pressKey").toString() != key())
                    return;
                if (action == "toggle"sv) {
                    if (m_item.has_value())
                        perform(m_item->card.get_string("toggle"sv).value_or(String {}));
                } else if (action == "expand"sv) {
                    if (auto* tab = bound_tab())
                        open_epoch_player(*m_owner, tab);
                } else if (action == "captions"sv) {
                    if (auto* tab = bound_tab())
                        show_epoch_captions(*tab);
                } else if (action == "visualize"sv) {
                    if (auto* tab = bound_tab())
                        visualize_tab(*tab, false);
                } else if (action == "visit"sv) {
                    if (auto* tab = bound_tab()) {
                        m_owner->activate_tab(m_owner->tab_index(tab));
                        m_owner->raise();
                        m_owner->activateWindow();
                    }
                } else if (action == "mute"sv) {
                    if (auto* tab = bound_tab()) {
                        tab->view().toggle_page_mute_state();
                        wake();
                    }
                } else {
                    perform(action);
                }
            });
            controls->addWidget(control);
            return control;
        };
        m_smaller = add(Symbol::Expand, "epochPlayerExpand", "Open the full player", "expand"sv, 24);
        m_smaller->setVisible(compact);
        m_mute = add(Symbol::Sound, "epochPlayerMute", "Mute this tab", "mute"sv, 28);
        m_mute->setVisible(!compact);
        controls->addStretch();
        m_previous = add(Symbol::Previous, "epochPlayerPrevious", "Previous track", "previous"sv, 30);
        m_previous->setVisible(!compact);
        m_back = add(Symbol::Rewind, "epochPlayerBack", "Back ten seconds", "back"sv, compact ? 25 : 35);
        m_toggle = add(Symbol::Play, "epochPlayerToggle", "Play", "toggle"sv, compact ? 35 : 44);
        m_forward = add(Symbol::Forward, "epochPlayerForward", "Forward ten seconds", "forward"sv, compact ? 25 : 35);
        m_next = add(Symbol::Next, "epochPlayerNext", "Next track", "next"sv, 30);
        m_next->setVisible(!compact);
        controls->addStretch();
        m_visualize = add(Symbol::Visualize, "epochPlayerVisualize", "Visualize this tab", "visualize"sv, compact ? 24 : 28);
        m_captions = add(Symbol::Captions, "epochPlayerCaptions", "Live captions", "captions"sv, compact ? 24 : 28);
        m_visit = add(Symbol::Visit, "epochPlayerVisit", "Switch to the source tab", "visit"sv, compact ? 24 : 28);
        layout->addLayout(controls);

        if (!compact) {
            auto* volume = new QHBoxLayout;
            volume->setSpacing(9);
            auto* label = new QLabel("Tab volume");
            volume->addWidget(label);
            m_level = new QSlider(Qt::Horizontal);
            m_level->setRange(0, 100);
            m_level->setObjectName("epochPlayerVolume");
            m_level->setAccessibleName("Source tab volume");
            m_level->setFixedHeight(19);
            m_percent = new QLabel;
            m_percent->setMinimumWidth(38);
            m_percent->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            for (auto* value : { label, m_percent }) {
                auto font = value->font();
                font.setPixelSize(12);
                value->setFont(font);
            }
            connect(m_level, &QSlider::valueChanged, this, [this](int value) {
                if (auto* tab = bound_tab()) {
                    set_epoch_tab_volume(*tab, static_cast<u8>(value));
                    m_percent->setText(QString("%1%").arg(value));
                }
            });
            volume->addWidget(m_level, 1);
            volume->addWidget(m_percent);
            layout->addLayout(volume);
        }

        m_refresh.setSingleShot(true);
        m_limit.setSingleShot(true);
        connect(&m_refresh, &QTimer::timeout, this, [this] { poll(); });
        connect(&m_limit, &QTimer::timeout, this, [this] {
            cancel();
            idle("Playback is unavailable", "Open the player again to retry");
        });
        host.installEventFilter(this);
        if (compact)
            parent.installEventFilter(this);
        style_controls();
        idle("Nothing playing", "Play music or a video in this window");
    }

    ~Panel() override { cancel(); }

    void select(Tab* preferred)
    {
        cancel();
        if (preferred && preferred->is_loaded())
            m_chosen = preferred->view().view_id();
        else
            m_chosen.clear();
        m_item.clear();
        m_rows.clear();
        disable();
        m_pick->setEnabled(false);
        wake();
    }

    void attached(bool expanded)
    {
        m_attached = expanded;
        if (expanded)
            wake();
        else {
            cancel();
            hide();
        }
    }

    void wake()
    {
        if (m_compact && !m_attached)
            return;
        if (!m_pending)
            m_refresh.start(70);
    }

private:
    bool eventFilter(QObject* object, QEvent* e) override
    {
        if (object == m_owner || (m_compact && object == parentWidget())) {
            if (e->type() == QEvent::Hide)
                cancel();
            if (e->type() == QEvent::Show || e->type() == QEvent::WindowStateChange)
                wake();
        }
        return QWidget::eventFilter(object, e);
    }

    void showEvent(QShowEvent* e) override
    {
        QWidget::showEvent(e);
        if (!m_compact)
            wake();
    }

    void hideEvent(QHideEvent* e) override
    {
        cancel();
        QWidget::hideEvent(e);
    }

    void changeEvent(QEvent* e) override
    {
        QWidget::changeEvent(e);
        if (e->type() == QEvent::PaletteChange && m_toggle)
            style_controls();
    }

    void paintEvent(QPaintEvent*) override
    {
        auto const& colors = Theme::chrome(*this);
        QPainter p(this);
        if (m_compact) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(colors.divider);
            p.setBrush(colors.toolbar);
            p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 10, 10);
        } else {
            p.fillRect(rect(), colors.toolbar);
        }
    }

    void style_controls()
    {
        auto const& colors = Theme::chrome(*this);
        auto accent = Theme::accent();
        auto track = Theme::is_dark() ? "#555554" : "#d7d4cb";
        auto style = QStringLiteral(
            "QSlider::groove:horizontal{height:4px;background:%1;border-radius:2px;}"
            "QSlider::sub-page:horizontal{background:%2;border-radius:2px;}"
            "QSlider::handle:horizontal{background:%2; width:12px; margin:-4px 0; border-radius:6px;}"
            "QSlider:disabled::handle:horizontal{background:transparent;}")
                         .arg(track, accent.name());
        m_seek->setStyleSheet(style);
        if (m_level)
            m_level->setStyleSheet(style);
        for (auto* label : findChildren<QLabel*>()) {
            auto ink = label == m_title ? colors.text : colors.muted;
            auto p = label->palette();
            p.setColor(QPalette::WindowText, ink);
            label->setPalette(p);
        }
    }

    void cancel()
    {
        m_refresh.stop();
        m_limit.stop();
        if (m_pending) {
            if (auto* hub = HubConnection::the_if_connected())
                hub->cancel_epoch_player(m_pending);
            m_pending = 0;
        }
    }

    bool active() const
    {
        if (!m_owner || !m_owner->isVisible() || m_owner->isMinimized() || m_owner->is_private() == WebView::IsPrivate::Yes)
            return false;
        return m_compact ? m_attached && parentWidget()->isVisible() : isVisible();
    }

    Tab* bound_tab() const
    {
        if (active() && m_item.has_value() && m_item->target.valid(m_owner))
            return m_item->target.tab;
        return nullptr;
    }

    QString key() const
    {
        return m_item.has_value() ? field(m_item->card, "key"sv) : QString {};
    }

    void poll()
    {
        if (!active() || m_pending)
            return;
        if (m_seek->isSliderDown() || (m_level && m_level->isSliderDown())) {
            m_refresh.start(220);
            return;
        }
        auto* hub = HubConnection::the_if_connected();
        if (!hub)
            return;
        HashMap<u64, Binding> bindings;
        Vector<u64> ids;
        for (int i = 0; i < m_owner->tab_count(); ++i) {
            auto* tab = m_owner->tab_at(i);
            if (!tab || !tab->is_loaded())
                continue;
            auto url = tab->url();
            if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials())
                continue;
            auto id = tab->view().view_id();
            if (m_chosen == id)
                ids.prepend(id);
            else if (ids.size() < 511)
                ids.append(id);
            else
                continue;
            bindings.set(id, Binding { tab, id, AK::move(url) });
        }
        if (ids.is_empty()) {
            m_rows.clear();
            idle("Nothing playing", "Play music or a video in this window");
            return;
        }
        m_limit.start(2500);
        m_pending = hub->query_epoch_player(AK::move(ids), [self = QPointer<Panel>(this), bindings = AK::move(bindings)](JsonValue data) {
            if (!self)
                return;
            self->m_pending = 0;
            self->m_limit.stop();
            if (self->active())
                self->update_sessions(data, bindings);
        });
    }

    void update_sessions(JsonValue const& response, HashMap<u64, Binding> const& bindings)
    {
        m_rows.clear();
        if (!response.is_object() || !response.as_object().has_array("sessions"sv)) {
            idle("Playback is unavailable", "Try again in a moment");
            return;
        }
        if (m_seek->isSliderDown() || (m_level && m_level->isSliderDown())) {
            m_refresh.start(220);
            return;
        }
        Vector<Row> candidates;
        JsonArray rows;
        for (auto const& item : response.as_object().get_array("sessions"sv)->values()) {
            if (!item.is_object())
                continue;
            auto const& data = item.as_object();
            auto id = data.get_u64("view"sv);
            if (!id.has_value())
                continue;
            auto target = bindings.get(*id);
            if (!target.has_value() || !target->valid(m_owner))
                continue;
            JsonObject row;
            row.set("view"sv, *id);
            row.set("playing"sv, data.get_bool("playing"sv).value_or(false));
            row.set("recent"sv, target->tab->property("epochVisited").toULongLong());
            rows.must_append(AK::move(row));
            candidates.append(Row { *target, data });
        }
        JsonObject query;
        query.set("private"sv, false);
        query.set("rows"sv, AK::move(rows));
        if (m_chosen.has_value())
            query.set("chosen"sv, *m_chosen);
        auto result = Epoch::answer("player:order"sv, AK::move(query));
        if (!result.has_value() || !result->is_object() || !result->as_object().has_array("order"sv)) {
            idle("Playback is unavailable", "Try again in a moment");
            return;
        }
        auto const& state = result->as_object();
        for (auto const& item : state.get_array("order"sv)->values()) {
            auto index = item.get_integer<size_t>().value_or(candidates.size());
            if (index < candidates.size())
                m_rows.append(candidates[index]);
        }
        auto selected = state.get_integer<size_t>("selected"sv);
        if (!selected.has_value() || *selected >= candidates.size()) {
            bool lost = state.get_bool("lost"sv).value_or(false);
            if (m_rows.is_empty() && m_compact)
                m_chosen.clear();
            idle(lost ? "Source unavailable" : "Nothing playing",
                m_rows.is_empty() ? "Play music or a video in this window" : "Choose another tab");
            return;
        }
        m_item = candidates[*selected];
        m_chosen = m_item->target.view;
        render();
        m_refresh.start(state.get_integer<int>("refresh"sv).value_or(1500));
    }

    void choose_source()
    {
        if (m_rows.is_empty() || !active())
            return;
        auto* menu = new QMenu(this);
        menu->setObjectName("epochPlayerSources");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (auto const& row : m_rows) {
            if (!row.target.valid(m_owner))
                continue;
            auto label = field(row.card, "title"sv);
            auto caption = QString("%1    ·    %2").arg(fontMetrics().elidedText(label, Qt::ElideRight, 208), field(row.card, "host"sv).left(44));
            auto* action = menu->addAction(caption.replace("&", "&&"));
            action->setCheckable(true);
            action->setChecked(m_chosen == row.target.view);
            connect(action, &QAction::triggered, this, [this, target = row.target] {
                if (target.valid(m_owner))
                    select(target.tab);
            });
        }
        if (menu->actions().isEmpty()) {
            menu->deleteLater();
            wake();
            return;
        }
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        menu->popup(m_pick->mapToGlobal(QPoint(0, m_pick->height())));
    }

    void set_timeline(Optional<JsonObject const&> time)
    {
        bool clock = time.has_value();
        bool enabled = clock && time->get_bool("seek"sv).value_or(false);
        m_seek->setVisible(clock);
        m_elapsed->setVisible(clock);
        m_duration->setVisible(clock);
        m_seek->setEnabled(enabled);
        m_back->setEnabled(clock && time->get_bool("back"sv).value_or(false));
        m_forward->setEnabled(clock && time->get_bool("forward"sv).value_or(false));
        if (clock) {
            m_elapsed->setText(field(*time, "now"sv));
            m_duration->setText(field(*time, "end"sv));
            QSignalBlocker guard(m_seek);
            m_seek->setRange(0, time->get_integer<int>("duration"sv).value_or(0));
            m_seek->setValue(time->get_integer<int>("position"sv).value_or(0));
            m_seek->setAccessibleDescription(m_elapsed->text() + " of " + m_duration->text());
        }
    }

    void disable()
    {
        for (auto* control : { m_smaller, m_mute, m_toggle, m_previous, m_next, m_forward, m_back, m_visualize, m_captions, m_visit })
            control->setEnabled(false);
        m_seek->setEnabled(false);
        if (m_level)
            m_level->setEnabled(false);
    }

    void idle(QString const& title, QString const& message)
    {
        m_item.clear();
        disable();
        m_title->display(title);
        m_artist->display(message);
        m_site->display({});
        m_toggle->change(Symbol::Play, "Play");
        m_pick->setEnabled(!m_rows.is_empty());
        set_timeline({});
        if (m_percent)
            m_percent->setText({});
        if (m_compact) {
            setVisible(!m_rows.is_empty() && m_attached);
            if (!isVisible())
                return;
        }
        if (active())
            m_refresh.start(2200);
    }

    void render()
    {
        auto* tab = bound_tab();
        if (!tab)
            return;
        auto const& data = m_item->card;
        auto title = field(data, "title"sv);
        auto artist = field(data, "artist"sv);
        auto host = field(data, "host"sv);
        m_title->display(title);
        m_artist->display(artist.isEmpty() ? host : artist);
        m_site->display(artist.isEmpty() ? "This window" : host);
        m_pick->setEnabled(m_rows.size() > 1);
        m_visit->setEnabled(true);
        m_smaller->setEnabled(true);
        m_previous->setEnabled(data.get_bool("previous"sv).value_or(false));
        m_next->setEnabled(data.get_bool("next"sv).value_or(false));
        auto playing = data.get_bool("playing"sv).value_or(false);
        m_toggle->change(playing ? Symbol::Pause : Symbol::Play, playing ? "Pause" : "Play");
        m_toggle->setEnabled(data.has_string("toggle"sv));
        set_timeline(data.get_object("time"sv));
        bool muted = tab->view().page_mute_state() == Web::HTML::MuteState::Muted;
        m_visualize->setEnabled(playing && !muted);
        m_captions->setEnabled(true);
        m_mute->setEnabled(true);
        m_mute->change(muted ? Symbol::Silent : Symbol::Sound, muted ? "Unmute this tab" : "Mute this tab");
        if (m_level) {
            QSignalBlocker guard(m_level);
            m_level->setValue(epoch_tab_volume(*tab));
            m_level->setEnabled(true);
            m_percent->setText(QString("%1%").arg(m_level->value()));
        }
        if (m_compact)
            show();
    }

    void perform(StringView name, int ms = 0)
    {
        auto* tab = bound_tab();
        auto* hub = HubConnection::the_if_connected();
        if (!tab || !hub || name.is_empty()) {
            wake();
            return;
        }
        JsonObject request;
        request.set("view"sv, tab->view().view_id());
        request.set("key"sv, m_item->card.get_string("key"sv).value());
        request.set("action"sv, MUST(String::from_utf8(name)));
        if (name == "seek"sv)
            request.set("position"sv, ms);
        cancel();
        disable();
        m_limit.start(2500);
        m_pending = hub->control_epoch_player(AK::move(request), [self = QPointer<Panel>(this)](JsonValue sent) {
            if (!self)
                return;
            self->m_pending = 0;
            self->m_limit.stop();
            if (!self->active())
                return;
            if (!sent.is_bool() || !sent.as_bool())
                self->m_artist->display("Playback changed. Refreshing…");
            self->m_refresh.start(145);
        });
    }

    QPointer<BrowserWindow> m_owner;
    bool m_compact { false };
    bool m_attached { false };
    u64 m_pending { 0 };
    QTimer m_refresh;
    QTimer m_limit;
    Optional<u64> m_chosen;
    Optional<Row> m_item;
    Vector<Row> m_rows;
    QString m_gesture;
    Line* m_title {};
    Line* m_artist {};
    Line* m_site {};
    QLabel* m_elapsed {};
    QLabel* m_duration {};
    SeekBar* m_seek {};
    QSlider* m_level {};
    QLabel* m_percent {};
    Button* m_pick {};
    Button* m_toggle {};
    Button* m_previous {};
    Button* m_next {};
    Button* m_back {};
    Button* m_forward {};
    Button* m_smaller {};
    Button* m_visit {};
    Button* m_visualize {};
    Button* m_captions {};
    Button* m_mute {};
};

}

void epoch_player_audio_changed(BrowserWindow& window)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    for (auto name : { "epochPlayerPanel", "epochSidebarPlayer" }) {
        if (auto* player = window.findChild<QWidget*>(name))
            static_cast<PlayerUI::Panel*>(player)->wake();
    }
}

void place_epoch_sidebar_player(QWidget& column, QBoxLayout& layout, bool expanded)
{
    auto* window = qobject_cast<BrowserWindow*>(column.window());
    if (!window || window->is_private() == WebView::IsPrivate::Yes)
        return;
    auto* panel = static_cast<PlayerUI::Panel*>(column.findChild<QWidget*>("epochSidebarPlayer", Qt::FindDirectChildrenOnly));
    if (!panel && !expanded)
        return;
    if (!panel)
        panel = new PlayerUI::Panel(*window, column, true);
    layout.addWidget(panel);
    panel->attached(expanded);
}

void open_epoch_player(BrowserWindow& window, Tab* preferred)
{
    if (window.is_private() == WebView::IsPrivate::Yes) {
        if (window.current_tab())
            show_epoch_notice(window.view(), "Open the media player in a regular window");
        return;
    }
    auto* dialog = window.findChild<QDialog*>("epochFloatingPlayer");
    if (dialog) {
        if (auto* panel = dialog->findChild<QWidget*>("epochPlayerPanel"); panel && preferred)
            static_cast<PlayerUI::Panel*>(panel)->select(preferred);
        dialog->showNormal();
        dialog->raise();
        dialog->activateWindow();
        return;
    }
    dialog = new QDialog(&window, Qt::Tool);
    dialog->setWindowTitle("Media player");
    dialog->setObjectName("epochFloatingPlayer");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* panel = new PlayerUI::Panel(window, *dialog, false);
    layout->addWidget(panel);
    panel->setFixedWidth(360);
    layout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    if (preferred)
        panel->select(preferred);
    dialog->show();
}

void add_epoch_player_action(QMenu& menu, Tab& tab)
{
    if (auto* host = qobject_cast<BrowserWindow*>(tab.window()); host && host->is_private() == WebView::IsPrivate::Yes)
        return;
    auto* action = menu.addAction("Show in media player…");
    action->setObjectName("epochPlayerForTab");
    auto* full = menu.addAction("Visualize this tab");
    auto* mini = menu.addAction("Float visualizer");
    auto* captions = menu.addAction("Live captions…");
    captions->setObjectName("epochCaptionsForTab");
    QObject::connect(captions, &QAction::triggered, &tab, [&tab] { show_epoch_captions(tab); });
    QObject::connect(full, &QAction::triggered, &tab, [&tab] { visualize_tab(tab, false); });
    QObject::connect(mini, &QAction::triggered, &tab, [&tab] { visualize_tab(tab, true); });
    QObject::connect(&menu, &QMenu::aboutToShow, &tab, [&tab, action, full, mini, captions] {
        auto* window = qobject_cast<BrowserWindow*>(tab.window());
        action->setVisible(window && window->is_private() == WebView::IsPrivate::No && tab.is_loaded()
            && tab.view().tab_indicator_visible(WebView::TabIndicator::PlayingAudio));
        full->setVisible(action->isVisible());
        mini->setVisible(action->isVisible());
        captions->setVisible(action->isVisible());
    });
    QObject::connect(action, &QAction::triggered, &tab, [&tab] {
        if (auto* window = qobject_cast<BrowserWindow*>(tab.window()); window && tab.is_loaded())
            open_epoch_player(*window, &tab);
    });
}

}
