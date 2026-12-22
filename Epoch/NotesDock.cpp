/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/ChatDock.h>
#include <Epoch/Focus.h>
#include <Epoch/Looks.h>
#include <Epoch/NotesDock.h>
#include <Epoch/Presentation.h>
#include <Epoch/Spaces.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/WebViewHints.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QList>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

namespace Ladybird {

class NotesDock;

static QList<NotesDock*>& live_notes_docks()
{
    static QList<NotesDock*> docks;
    return docks;
}

class NotesDock final : public QWidget {
public:
    static constexpr int MIN_WIDTH = 320, DEFAULT_WIDTH = 380, MAX_WIDTH = 760, MIN_PAGE_WIDTH = 480;

    NotesDock(QBoxLayout& row, WebContentView& source)
        : QWidget(row.parentWidget())
        , m_source(&source)
        , m_tab(row.parentWidget())
    {
        setObjectName(QStringLiteral("EpochNotesDock"));
        setAttribute(Qt::WA_DeleteOnClose);
        live_notes_docks().append(this);
        QObject::connect(&source, &QObject::destroyed, this, &QWidget::close);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(1, 0, 0, 0);
        layout->setSpacing(0);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(14, 6, 9, 6);
        header->setSpacing(5);
        auto* title = new QLabel(QStringLiteral("Notes"), this);
        auto font = title->font();
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        header->addWidget(title, 1);
        auto button = [this, header](QString tooltip, auto action) {
            auto* control = new QToolButton(this);
            control->setAccessibleName(tooltip);
            control->setToolTip(tooltip);
            control->setAutoRaise(true);
            QObject::connect(control, &QToolButton::clicked, this, AK::move(action));
            header->addWidget(control);
            return control;
        };
        m_expand = button(QStringLiteral("Open notes in a tab"), [this] { open_in_tab(); });
        m_expand->setObjectName("epochExpandNotes");
        m_close = button(QStringLiteral("Close notes"), [this] { request_close(); });
        update_header();
        layout->addLayout(header);
        m_view = new WebContentView(this);
        m_view->setAcceptDrops(false);
        m_view->set_window_position({ window()->x(), window()->y() });
        m_view->set_window_size({ window()->width(), window()->height() });
        m_view->on_open_new_view = [this](auto activate, Web::HTML::WebViewHints hints, u64 id) {
            if (m_source && m_source->on_open_new_view)
                m_source->on_open_new_view(activate, AK::move(hints), id);
        };
        m_view->on_close = [this] { close(); };
        m_view->on_url_change = [this](URL::URL const& url) {
            if (url != URL::URL::about("blank"sv) && !is_notes(url))
                close();
        };
        layout->addWidget(m_view, 1);
        // Drag the left edge to resize; double-click it for the default width.
        m_grip = new QWidget(this);
        m_grip->setObjectName("epochNotesDockGrip");
        m_grip->setCursor(Qt::SizeHorCursor);
        m_grip->installEventFilter(this);
        row.parentWidget()->installEventFilter(this);
        row.setDirection(QBoxLayout::LeftToRight);
        row.setStretch(0, 7);
        row.addWidget(this);
        m_width = Application::settings().tab_settings().notes_panel_width.value_or(DEFAULT_WIDTH);
        fit_width();
        show();
    }

    virtual ~NotesDock() override
    {
        live_notes_docks().removeOne(this);
    }

    void open(URL::URL const& url)
    {
        if (m_closing) {
            stop_closing();
            m_opened = false; // The page froze itself to leave, so load it again.
        }
        if (!m_opened || url != m_last_url) {
            m_last_url = url;
            m_view->load(url);
        }
        m_opened = true;
        m_view->setFocus();
    }

    void request_close()
    {
        if (m_closing)
            return;
        if (!m_view || m_view->is_loading() || !isVisible() || !ThemedPage::request_notes_leave(*m_view)) {
            finish_close();
            return;
        }
        m_closing = true;
        if (!m_close_timer) {
            m_close_timer = new QTimer(this);
            m_close_timer->setSingleShot(true);
            QObject::connect(m_close_timer, &QTimer::timeout, this, [this] { finish_close(); });
        }
        m_close_timer->start(500);
    }

    void finish_close()
    {
        stop_closing();
        hide();
        close();
    }

    // The note could not be saved: keep it in reach with its message. Closing a second time discards the edits.
    void keep_open()
    {
        if (!m_closing)
            return;
        if (exchange(m_save_failed, true))
            return finish_close();
        stop_closing();
    }

    bool is_closing() const { return m_closing; }

    u64 view_id() const { return m_view ? m_view->view_id() : 0; }

    static NotesDock* find(QWidget* tab)
    {
        if (!tab)
            return nullptr;
        return static_cast<NotesDock*>(tab->findChild<QWidget*>(QStringLiteral("EpochNotesDock"), Qt::FindDirectChildrenOnly));
    }

    // Applies the chosen width, narrowed if the window or sibling panel leaves the page too little room.
    void fit_width(bool adjust_sibling = true)
    {
        auto* tab = parentWidget();
        if (!tab)
            return;
        auto* sibling = tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly);
        if (sibling && !sibling->isHidden()) {
            auto budget = max(0, tab->width() - MIN_PAGE_WIDTH);
            auto cap = adjust_sibling ? budget - MIN_WIDTH : budget - sibling->width();
            setFixedWidth(clamp(m_width, MIN_WIDTH, max(MIN_WIDTH, min(MAX_WIDTH, cap))));
            if (adjust_sibling)
                fit_chat_dock(*tab);
            return;
        }
        auto room = tab->width() - MIN_PAGE_WIDTH;
        setFixedWidth(clamp(m_width, MIN_WIDTH, max(MIN_WIDTH, min(MAX_WIDTH, room))));
    }

private:
    void stop_closing()
    {
        m_closing = false;
        if (m_close_timer)
            m_close_timer->stop();
    }

    void save_width()
    {
        auto tabs = Application::settings().tab_settings();
        tabs.notes_panel_width = static_cast<u16>(m_width);
        Application::settings().set_tab_settings(AK::move(tabs));
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == parentWidget() && event->type() == QEvent::Resize)
            fit_width(false);
        if (watched != m_grip)
            return QWidget::eventFilter(watched, event);
        switch (event->type()) {
        case QEvent::MouseButtonDblClick:
            m_width = DEFAULT_WIDTH;
            fit_width();
            save_width();
            return true;
        case QEvent::MouseButtonPress:
            m_drag_right = static_cast<QMouseEvent*>(event)->globalPosition().x() + width();
            return true;
        case QEvent::MouseMove:
            if (auto* mouse = static_cast<QMouseEvent*>(event); mouse->buttons() & Qt::LeftButton) {
                m_width = clamp(qRound(m_drag_right - mouse->globalPosition().x()), MIN_WIDTH, MAX_WIDTH);
                fit_width();
            }
            return true;
        case QEvent::MouseButtonRelease:
            save_width();
            return true;
        default:
            return QWidget::eventFilter(watched, event);
        }
    }

    void hideEvent(QHideEvent* event) override
    {
        QWidget::hideEvent(event);
        if (m_tab)
            fit_chat_dock(*m_tab);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QWidget::resizeEvent(event);
        if (m_grip) {
            m_grip->setGeometry(0, 0, 5, height());
            m_grip->raise();
        }
    }

    void paintEvent(QPaintEvent*) override
    {
        auto const& colors = Theme::chrome(*this);
        QPainter painter(this);
        painter.fillRect(rect(), colors.toolbar);
        painter.setPen(colors.divider);
        painter.drawLine(0, 0, 0, height());
    }

    void changeEvent(QEvent* event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange && m_close)
            update_header();
    }

    void update_header()
    {
        auto const& colors = Theme::chrome(*this);
        m_expand->setIcon(create_chrome_icon(ChromeIcon::ExternalLink, colors.icon));
        m_close->setIcon(create_chrome_icon(ChromeIcon::Close, colors.icon));
        auto style = QStringLiteral("QToolButton{color:%1;background:transparent;border:0;padding:5px;border-radius:6px;}"
                                    "QToolButton:hover,QToolButton:focus{background:%2;}")
                         .arg(colors.text.name(), colors.hover.name(QColor::HexArgb));
        for (auto* control : findChildren<QToolButton*>(QString(), Qt::FindDirectChildrenOnly))
            control->setStyleSheet(style);
        if (auto* title = findChild<QLabel*>(QString(), Qt::FindDirectChildrenOnly))
            title->setStyleSheet(QStringLiteral("color:%1;").arg(colors.text.name()));
    }

    void open_in_tab()
    {
        auto* host = qobject_cast<BrowserWindow*>(window());
        if (!m_source || !m_view || !host || !host->can_change_tab_set() || !host->current_tab()
            || !isVisible() || epoch_presenting(*m_source) || host->is_private() == WebView::IsPrivate::Yes
            || m_view->is_private() == WebView::IsPrivate::Yes || &host->view() != m_source || !is_notes(m_view->url()))
            return;
        if (!m_view->is_loading() && ThemedPage::request_notes_open_in_tab(*m_view))
            return;
        auto& tab = host->create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        tab.navigate(URL::URL::about("notes"sv));
        close();
    }

    static bool is_notes(URL::URL const& url)
    {
        return url.scheme() == "about"sv && url.serialize_path() == "notes"sv;
    }

    QPointer<WebContentView> m_source;
    QPointer<QWidget> m_tab;
    QToolButton* m_close { nullptr };
    QToolButton* m_expand { nullptr };
    QWidget* m_grip { nullptr };
    qreal m_drag_right { 0 };
    int m_width { DEFAULT_WIDTH };
    WebContentView* m_view { nullptr };
    QTimer* m_close_timer { nullptr };
    URL::URL m_last_url;
    bool m_opened { false };
    bool m_closing { false };
    bool m_save_failed { false };
};

void open_notes_dock(WebContentView& source, StringView id)
{
    if (source.is_private() == WebView::IsPrivate::Yes || epoch_presenting(source))
        return;
    auto* tab = source.parentWidget();
    auto* row = tab ? qobject_cast<QBoxLayout*>(tab->layout()) : nullptr;
    auto* panel = NotesDock::find(tab);
    bool embed = row && row->indexOf(&source) == 0 && !Focus::hides_chat(source) && (panel || tab->width() >= 810);
    if (!embed) {
        auto tab_address = id.is_empty() ? "about:notes"_string : MUST(String::formatted("about:notes?id={}", id));
        if (auto url = URL::Parser::basic_parse(tab_address); url.has_value())
            source.open_url_in_new_tab(*url, Web::HTML::ActivateTab::Yes);
        return;
    }
    auto panel_address = id.is_empty() ? "about:notes?panel=1"_string : MUST(String::formatted("about:notes?panel=1&id={}", id));
    auto url = URL::Parser::basic_parse(panel_address);
    if (!url.has_value())
        return;
    if (tab->width() < NotesDock::MIN_PAGE_WIDTH + NotesDock::MIN_WIDTH * 2)
        close_chat_dock(*tab);
    if (!panel)
        panel = new NotesDock(*row, source);
    panel->open(*url);
}

void toggle_notes_dock(WebContentView& source)
{
    if (source.is_private() == WebView::IsPrivate::Yes || epoch_presenting(source))
        return;
    if (Focus::hides_chat(source))
        return show_epoch_notice(source, "Notes panels are hidden during focus");
    if (auto* panel = NotesDock::find(source.parentWidget())) {
        panel->request_close();
        return;
    }
    open_notes_dock(source);
}

void fit_notes_dock(QWidget& tab)
{
    if (auto* panel = NotesDock::find(&tab); panel && !panel->isHidden())
        panel->fit_width(false);
}

void close_notes_dock(QWidget& tab)
{
    if (auto* panel = NotesDock::find(&tab))
        panel->request_close();
}

static NotesDock* find_notes_dock_for_page(u64 page_id)
{
    auto owner = epoch_owner_view_id(page_id);
    if (!owner.has_value())
        return nullptr;
    for (auto* dock : live_notes_docks()) {
        if (dock && dock->view_id() == *owner)
            return dock;
    }
    return nullptr;
}

BrowserWindow* notes_dock_window_for_page(u64 page_id)
{
    auto* dock = find_notes_dock_for_page(page_id);
    if (!dock)
        return nullptr;
    auto* window = qobject_cast<BrowserWindow*>(dock->window());
    return window && window->is_private() == WebView::IsPrivate::No ? window : nullptr;
}

void close_notes_dock_for_page(u64 page_id)
{
    if (auto* dock = find_notes_dock_for_page(page_id))
        dock->request_close();
}

void finish_close_notes_dock_for_page(u64 page_id, bool only_if_closing)
{
    if (auto* dock = find_notes_dock_for_page(page_id); dock && (!only_if_closing || dock->is_closing()))
        dock->finish_close();
}

void keep_notes_dock_for_page(u64 page_id)
{
    if (auto* dock = find_notes_dock_for_page(page_id))
        dock->keep_open();
}

static QIcon notes_toolbar_icon(QColor color)
{
    QIcon result;
    QPainterPath page;
    page.addRoundedRect(QRectF(3.25, 2.5, 11.5, 13.0), 2.0, 2.0);

    for (auto scale : ICON_DEVICE_PIXEL_RATIOS) {
        QPixmap pixmap(18 * scale, 18 * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(page);
        painter.drawLine(QPointF(6.25, 6.25), QPointF(11.75, 6.25));
        painter.drawLine(QPointF(6.25, 9.0), QPointF(11.75, 9.0));
        painter.drawLine(QPointF(6.25, 11.75), QPointF(9.5, 11.75));
        painter.end();
        result.addPixmap(pixmap);
    }
    return result;
}

void update_epoch_notes_icon(QWidget& toolbar)
{
    if (auto* action = toolbar.findChild<QAction*>("epochToggleNotes", Qt::FindDirectChildrenOnly)) {
        auto palette = Theme::chrome_palette(toolbar);
        action->setIcon(notes_toolbar_icon(Theme::chrome(palette).icon));
    }
}

QAction& epoch_notes_action(QWidget& toolbar)
{
    auto* action = new QAction("Notes", &toolbar);
    action->setObjectName("epochToggleNotes");
    update_epoch_notes_icon(toolbar);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    action->setToolTip(QString("Notes (%1)").arg(action->shortcut().toString(QKeySequence::NativeText)));
    QObject::connect(action, &QAction::triggered, &toolbar, [&toolbar] {
        if (auto* window = qobject_cast<BrowserWindow*>(toolbar.window()); window && window->current_tab() && window->current_tab()->is_loaded())
            toggle_notes_dock(window->view());
    });
    toolbar.addAction(action);
    return *action;
}

}
