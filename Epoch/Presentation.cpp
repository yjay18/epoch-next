/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/ChatAgent.h>
#include <Epoch/Dictation.h>
#include <Epoch/Epoch.h>
#include <Epoch/Focus.h>
#include <Epoch/Ghost/Desk.h>
#include <Epoch/LiveTile.h>
#include <Epoch/Logins.h>
#include <Epoch/Inspector/Read.h>
#include <Epoch/PlayerControls.h>
#include <Epoch/Presentation.h>
#include <Epoch/Restyle.h>
#include <Epoch/SplitView.h>
#include <LibCore/Promise.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QLabel>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

namespace {

enum class Mode {
    Hidden,
    Loading,
    Paused,
    Checking,
    Unavailable,
    Showing
};

// An opaque sibling replaces the entire tab container, including remote
// content layers, split controls and any Chat dock. No screenshot is involved.
class Curtain final : public QWidget {
public:
    explicit Curtain(QWidget& parent)
        : QWidget(&parent)
    {
        setObjectName("epochCurtain");
        setAttribute(Qt::WA_OpaquePaintEvent);
        setFocusPolicy(Qt::StrongFocus);
        set_mode(Mode::Hidden);
    }

    void set_mode(Mode mode)
    {
        switch (mode) {
        case Mode::Loading:
            m_title = "Page hidden";
            m_detail = "Waiting for the page to finish loading.";
            break;
        case Mode::Checking:
            m_title = "Checking this page";
            m_detail = "Looking for sensitive fields.";
            break;
        case Mode::Paused:
            m_title = "Presentation paused";
            m_detail = "Choose Show page when you’re ready.";
            break;
        case Mode::Unavailable:
            m_title = "This page stays hidden";
            m_detail = "Choose another tab or end presentation mode.";
            break;
        default:
            m_title = "Page hidden";
            m_detail = "Choose Show page when you’re ready.";
            break;
        }
        setAccessibleName(m_title);
        setAccessibleDescription(m_detail);
        update();
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient night(0, 0, 0, height());
        night.setColorAt(0, QColor(22, 30, 45));
        night.setColorAt(1, QColor(34, 50, 67));
        p.fillRect(rect(), night);
        auto h = height();
        auto w = width();
        auto scene = qMin<qreal>(140., h * .21);
        p.setPen(Qt::NoPen);
        for (auto layer : { 0, 1, 2 }) {
            QPainterPath wave;
            auto y = h - scene + layer * scene * .26;
            wave.moveTo(0, y);
            wave.cubicTo(w * .35, y + scene * (layer == 1 ? -.5 : .48), w * .51, y + scene * (layer == 1 ? .68 : -.78), w, y + scene * .04);
            wave.lineTo(w, h);
            wave.lineTo(0, h);
            wave.closeSubpath();
            p.fillPath(wave, layer == 0 ? QColor("#31465a") : layer == 1 ? QColor("#293e52")
                                                                         : QColor("#1a293b"));
        }
        auto center = h * .46;
        if (h > 260) {
            QPointF mark(w / 2., center - 48);
            p.setBrush(QColor(48, 65, 81));
            p.drawEllipse(mark, 30., 30.);
            p.setPen(QPen(QColor(255, 195, 141), 3.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(mark + QPointF(-4, -7), mark + QPointF(-4, 7));
            p.drawLine(mark + QPointF(4, -7), mark + QPointF(4, 7));
        }
        auto font = this->font();
        font.setPixelSize(w < 490 ? 22 : 30);
        font.setWeight(QFont::DemiBold);
        p.setFont(font);
        p.setPen(QColor(248, 249, 250));
        p.drawText(QRectF(8, center - 4, w - 16, 44), Qt::AlignCenter, m_title);
        font.setPixelSize(14);
        font.setWeight(QFont::Normal);
        p.setFont(font);
        p.setPen(QColor(194, 206, 220));
        p.drawText(QRectF(16, center + 48, w - 32, 54), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, m_detail);
    }

private:
    QString m_title;
    QString m_detail;
};

class Presentation final : public QWidget {
public:
    Presentation(BrowserWindow& window, QVBoxLayout& layout, String session)
        : QWidget(window.centralWidget())
        , m_window(&window)
        , m_curtain(new Curtain(*window.centralWidget()))
        , m_session(AK::move(session))
    {
        setObjectName("epochPresentation");
        setFixedHeight(46);
        auto* row = new QHBoxLayout(this);
        row->setSpacing(8);
        row->setContentsMargins(16, 0, 12, 0);
        auto* status = new QLabel("Presenting");
        status->setObjectName("epochPresentLabel");
        row->addWidget(status);
        m_site = new PlayerUI::Line(12, QFont::Medium);
        row->addWidget(m_site, 1);
        auto button = [this, row](char const* name, QString title, auto action) {
            auto* control = new QPushButton(title);
            control->setObjectName(name);
            control->setCursor(Qt::PointingHandCursor);
            control->setAutoDefault(false);
            row->addWidget(control);
            connect(control, &QPushButton::clicked, this, AK::move(action));
            return control;
        };
        m_prev = button("epochPresentPrevious", "‹", [this] { step(-1); });
        m_prev->setAccessibleName("Previous tab");
        m_number = new QLabel;
        row->addWidget(m_number);
        m_next = button("epochPresentNext", "›", [this] { step(1); });
        m_next->setAccessibleName("Next tab");
        row->addSpacing(4);
        m_action = button("epochPresentToggle", "Show page", [this] {
            if (m_mode == Mode::Showing || m_mode == Mode::Checking)
                pause(Mode::Paused);
            else
                check();
        });
        button("epochPresentEnd", "End", [this] { end(); });
        setStyleSheet(QStringLiteral(
            "QWidget#epochPresentation{background:#131c2a;}"
            "QLabel{color:#c6d0dd;font-size:12px;}"
            "QLabel#epochPresentLabel{color:#ffd4ac;font-weight:600;}"
            "QPushButton{border:none;background:#2b384b;border-radius:7px;color:#f4f7fb;padding:0 12px;height:29px;font-size:12px;font-weight:550;}"
            "QPushButton:hover{background:#3c4e65;} QPushButton:focus{border:1px solid #ffc092;}"
            "QPushButton:disabled{color:#8591a2;}"
            "QPushButton#epochPresentNext,QPushButton#epochPresentPrevious{font-size:21px;padding:0 9px;}"
            "QPushButton#epochPresentToggle{color:#15283a;background:#bce6d8;min-width:70px;}"
            "QPushButton#epochPresentToggle:hover{background:#d6f7ec;}"
            "QPushButton#epochPresentToggle:disabled{background:#354256;color:#a8b7c8;}"));
        setAttribute(Qt::WA_StyledBackground);
        layout.insertWidget(0, this);
        layout.insertWidget(1, m_curtain, 1);
        window.setProperty("epochPresenting", true);
        window.setWindowTitle("Presenting · Epoch Next");
        auto& tabs = window.tab_widget();
        window.current_tab()->close_popovers();
        tabs.hide();
        tabs.set_tab_bar_visible(false);
        tabs.update_bookmarks_bar_visibility();
        for (int i = 0; i < window.tab_count(); ++i) {
            if (auto* tab = window.tab_at(i); tab->is_loaded())
                close_epoch_tile(tab->view());
        }
        refresh_epoch_split(*window.current_tab());
        for (auto name : { "epochToggleChat", "epochToggleNotes" }) {
            if (auto* action = window.findChild<QAction*>(name))
                action->setVisible(false);
        }
        show();
        connect(&tabs, &TabWidget::current_tab_changed, this, [this] { bind(); });
        connect(&window.fullscreen_mode(), &FullscreenMode::on_exit_fullscreen, this, [this] { pause(Mode::Paused); });
        bind();
        check();
    }

    ~Presentation() override
    {
        if (!m_session.is_empty())
            epoch_finish_presentation(m_session);
    }

    void pause(Mode mode)
    {
        if (!m_window || m_session.is_empty())
            return;
        ++m_epoch;
        JsonObject query;
        query.set("session"sv, m_session);
        (void)Epoch::answer("present:pause"sv, AK::move(query));
        m_window->tab_widget().hide();
        m_curtain->set_mode(mode);
        m_curtain->show();
        m_site->display({});
        display(mode);
    }

    void end()
    {
        if (!m_window || m_session.is_empty())
            return;
        ++m_epoch;
        auto& tabs = m_window->tab_widget();
        auto session = exchange(m_session, String {});
        m_window->setProperty("epochPresenting", false);
        setObjectName({});
        hide();
        m_curtain->hide();
        m_curtain->deleteLater();
        tabs.set_tab_bar_visible(!m_window->fullscreen_mode().is_api_fullscreen());
        tabs.update_bookmarks_bar_visibility();
        for (auto const& dock : m_docks) {
            if (dock)
                dock->show();
        }
        Focus::restore(*m_window);
        for (auto name : { "epochToggleChat", "epochToggleNotes" }) {
            if (auto* action = m_window->findChild<QAction*>(name))
                action->setVisible(true);
        }
        tabs.show();
        if (auto* current = m_window->current_tab()) {
            refresh_epoch_split(*current);
            m_window->tab_title_changed(m_window->tab_index(current), current->title());
            current->view().setFocus(Qt::ShortcutFocusReason);
        }
        epoch_finish_presentation(session);
        deleteLater();
    }

private:
    void display(Mode mode)
    {
        m_mode = mode;
        m_action->setText(mode == Mode::Showing ? "Pause" : mode == Mode::Checking ? "Cancel"
                : mode == Mode::Unavailable                                        ? "Check again"
                                                                                   : "Show page");
        m_action->setEnabled(mode != Mode::Loading && m_window->current_tab());
        auto index = m_window->tab_index(m_window->current_tab());
        m_number->setText(QStringLiteral("%1 / %2").arg(index + 1).arg(m_window->tab_count()));
        m_prev->setEnabled(index > 0);
        m_next->setEnabled(index + 1 < m_window->tab_count());
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        m_site->setVisible(width() >= 560);
        for (auto* part : { static_cast<QWidget*>(m_prev), static_cast<QWidget*>(m_next), static_cast<QWidget*>(m_number) })
            part->setVisible(width() >= 520);
        auto* row = layout();
        auto leading = width() >= 380 && BrowserWindow::has_chrome_in_titlebar() ? 94 : 16;
        row->setContentsMargins(leading, 0, 12, 0);
    }

    void step(int delta)
    {
        auto i = m_window->tab_index(m_window->current_tab()) + delta;
        if (i >= 0 && i < m_window->tab_count())
            m_window->activate_tab(i);
    }

    void bind()
    {
        if (m_session.is_empty() || !m_window)
            return;
        delete m_connections.data();
        m_connections = new QObject(this);
        auto* tab = m_window->current_tab();
        if (!tab)
            return pause(Mode::Hidden);
        auto changed = [this, tab] { pause(tab->is_loading() ? Mode::Loading : Mode::Hidden); };
        connect(tab, &Tab::loading_changed, m_connections, changed);
        connect(tab, &Tab::url_changed, m_connections, changed);
        connect(tab, &Tab::capture_in_use_changed, m_connections, changed);
        connect(&tab->view(), &WebContentView::crash_overlay_changed, m_connections, changed);
        changed();
    }

    JsonObject source(Tab& tab) const
    {
        auto& view = tab.view();
        JsonObject query;
        query.set("session"sv, m_session);
        query.set("view"sv, view.view_id());
        query.set("pid"sv, view.web_content_pid());
        query.set("url"sv, view.url().serialize());
        query.set("title"sv, ak_string_from_qstring(tab.title().left(1000)));
        query.set("private"sv, view.is_private() == WebView::IsPrivate::Yes);
        query.set("capture"sv, view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) || view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone) || view.tab_indicator_visible(WebView::TabIndicator::UsingLocation));
        query.set("sensitive"sv, view.input_method_state().is_sensitive || tab.is_in_report_review());
        query.set("loading"sv, tab.is_loading() || view.is_loading());
        return query;
    }

    void check()
    {
        if (!m_window || !m_window->current_tab() || m_session.is_empty())
            return;
        auto& tab = *m_window->current_tab();
        if (tab.is_loading() || tab.view().is_loading())
            return pause(Mode::Loading);
        pause(Mode::Checking);
        auto result = Epoch::answer("present:check"sv, source(tab));
        if (!result.has_value() || !result->is_object())
            return pause(Mode::Unavailable);
        auto ticket = result->as_object().get_string("ticket"sv);
        if (!ticket.has_value())
            return pause(Mode::Unavailable);
        QTimer::singleShot(5000, this, [this, epoch = m_epoch] {
            if (m_epoch == epoch && m_mode == Mode::Checking)
                pause(Mode::Unavailable);
        });
        auto inspection = tab.view().request_epoch_page_tool("surface"_string);
        inspection->when_rejected([self = QPointer<Presentation>(this), epoch = m_epoch](Error const&) {
            if (self && self->m_epoch == epoch)
                self->pause(Mode::Unavailable);
        });
        inspection->when_resolved([self = QPointer<Presentation>(this), epoch = m_epoch, expected = QPointer<Tab>(&tab), ticket = ticket.release_value()](String const& message) {
            if (!self || !self->m_window || !expected || epoch != self->m_epoch || self->m_window->current_tab() != expected)
                return;
            auto document = JsonValue::from_string(message);
            if (document.is_error())
                return self->pause(Mode::Unavailable);
            auto query = self->source(*expected);
            query.set("ticket"sv, ticket);
            query.set("document"sv, document.release_value());
            auto reply = Epoch::answer("present:show"sv, AK::move(query));
            if (!reply.has_value() || !reply->is_object() || !reply->as_object().get_bool("visible"sv).value_or(false))
                return self->pause(Mode::Unavailable);
            ChatAgent::pause_all("Presentation"sv);
            for (auto name : { "EpochChatDock", "EpochNotesDock" }) {
                if (auto* dock = expected->findChild<QWidget*>(name); dock && !dock->isHidden()) {
                    self->m_docks.append(dock);
                    dock->hide();
                }
            }
            self->m_site->display(qstring_from_ak_string(reply->as_object().get_string("site"sv).value()));
            self->display(Mode::Showing);
            self->m_curtain->hide();
            self->m_window->tab_widget().show();
            expected->view().setFocus(Qt::ShortcutFocusReason);
        });
    }

    QPointer<BrowserWindow> m_window;
    Curtain* m_curtain;
    String m_session;
    QPointer<QObject> m_connections;
    QList<QPointer<QWidget>> m_docks;
    PlayerUI::Line* m_site { nullptr };
    QLabel* m_number { nullptr };
    QPushButton* m_action { nullptr };
    QPushButton* m_prev { nullptr };
    QPushButton* m_next { nullptr };
    u64 m_epoch { 0 };
    Mode m_mode { Mode::Hidden };
};

Presentation* current(QWidget& window)
{
    if (!epoch_presenting(window))
        return nullptr;
    return static_cast<Presentation*>(window.window()->findChild<QWidget*>("epochPresentation"));
}

}

bool epoch_presenting(QWidget const& widget)
{
    return widget.window()->property("epochPresenting").toBool();
}

void toggle_epoch_presentation(BrowserWindow& window)
{
    if (auto* active = current(window))
        return active->end();
    auto* layout = qobject_cast<QVBoxLayout*>(window.centralWidget()->layout());
    if (!layout || !window.current_tab() || window.fullscreen_mode().is_api_fullscreen())
        return;
    JsonObject query;
    query.set("private"sv, window.is_private() == WebView::IsPrivate::Yes);
    auto result = Epoch::answer("present:begin"sv, AK::move(query));
    if (!result.has_value() || !result->is_object())
        return show_epoch_notice(window.view(), "Start a presentation in a regular window");
    pause_epoch_ghosts(window);
    stop_epoch_dictation();
    dismiss_epoch_password_prompts(window);
    new Presentation(window, *layout, result->as_object().get_string("session"sv).value());
}

void cover_epoch_presentation(TabWidget& tabs)
{
    if (auto* active = current(tabs))
        active->pause(Mode::Hidden);
}

void epoch_sensitive_input(WebContentView& view)
{
    clear_epoch_restyle_for_view(view);
    stop_epoch_dictation(&view);
    TextLens::cancel(view);
    close_epoch_tile(view);
    if (auto* host = qobject_cast<BrowserWindow*>(view.window()); host && host->current_tab() && &host->view() == &view) {
        if (auto* active = current(*host))
            active->pause(Mode::Unavailable);
    }
}

}
