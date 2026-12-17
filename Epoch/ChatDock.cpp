/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/ChatDock.h>
#include <Epoch/Epoch.h>
#include <Epoch/Focus.h>
#include <Epoch/NotesDock.h>
#include <Epoch/Presentation.h>
#include <Epoch/TabHost.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/WebViewHints.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QToolButton>
#include <QWidget>

namespace Ladybird {

// A second Ladybird view created on demand, in this tab only. It has no opener relationship
// to the source site. The only text crossing over is a Rust-owned, expiring attachment.
class ChatDock final : public QWidget {
public:
    ChatDock(QBoxLayout& row, WebContentView& source)
        : QWidget(row.parentWidget())
        , m_source(&source)
        , m_tab(row.parentWidget())
    {
        setObjectName(QStringLiteral("EpochChatDock"));
        setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(&source, &QObject::destroyed, this, &QWidget::close);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(1, 0, 0, 0);
        layout->setSpacing(0);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(14, 6, 9, 6);
        header->setSpacing(5);
        auto* title = new QLabel(QStringLiteral("Chat"), this);
        auto font = title->font();
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        header->addWidget(title, 1);
        auto button = [this, header](QString text, QString tooltip, auto action) {
            auto* control = new QToolButton(this);
            control->setText(text);
            control->setAccessibleName(tooltip);
            control->setToolTip(tooltip);
            control->setAutoRaise(true);
            QObject::connect(control, &QToolButton::clicked, this, AK::move(action));
            header->addWidget(control);
            return control;
        };
        button(QStringLiteral("Attach page"), QStringLiteral("Review text from this page"), [this] {
            if (m_source)
                ask_about_page(*m_source, false);
        });
        m_expand = button({}, QStringLiteral("Move chat to a tab"), [this] { move_to_tab(); });
        m_expand->setObjectName("epochExpandChat");
        m_close = button({}, QStringLiteral("Close chat"), [this] { close(); });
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
            if (url != URL::URL::about("blank"sv) && !is_chat(url))
                close();
        };
        layout->addWidget(m_view, 1);
        // Drag the left edge to resize; double-click it for the default width.
        m_grip = new QWidget(this);
        m_grip->setObjectName("epochChatDockGrip");
        m_grip->setCursor(Qt::SizeHorCursor);
        m_grip->installEventFilter(this);
        row.parentWidget()->installEventFilter(this);
        row.setDirection(QBoxLayout::LeftToRight);
        row.setStretch(0, 7);
        row.addWidget(this);
        m_width = Application::settings().tab_settings().chat_panel_width.value_or(DEFAULT_WIDTH);
        fit_width();
        m_subscription = Epoch::register_page_sender([this](auto const&, JsonValue const& event) {
            if (event.is_object() && event.as_object().get_string("event"sv) == "chat:enabled"sv
                && !event.as_object().get_object("data"sv).value_or(JsonObject {}).get_bool("enabled"sv).value_or(false))
                close();
        });
        show();
    }

    virtual ~ChatDock() override { Epoch::unregister_page_sender(m_subscription); }

    void open(URL::URL const& url)
    {
        // Updating just the fragment leaves the current conversation and draft in place.
        auto current = m_view->url();
        if (m_opened && is_chat(current) && url.fragment().has_value()) {
            current.set_fragment(url.fragment());
            m_view->load(current);
        } else if (!m_opened || url.fragment().has_value()) {
            m_view->load(url);
        }
        m_opened = true;
        m_view->setFocus();
    }

    static ChatDock* find(QWidget* tab)
    {
        if (!tab)
            return nullptr;
        return static_cast<ChatDock*>(tab->findChild<QWidget*>(QStringLiteral("EpochChatDock"), Qt::FindDirectChildrenOnly));
    }

    static constexpr int MIN_WIDTH = 320, DEFAULT_WIDTH = 380, MAX_WIDTH = 760, MIN_PAGE_WIDTH = 480;

    // Applies the chosen width, narrowed if the window or sibling panel leaves the page too little room.
    void fit_width(bool adjust_sibling = true)
    {
        auto* tab = parentWidget();
        if (!tab)
            return;
        auto* sibling = tab->findChild<QWidget*>(QStringLiteral("EpochNotesDock"), Qt::FindDirectChildrenOnly);
        if (sibling && !sibling->isHidden()) {
            auto budget = max(0, tab->width() - MIN_PAGE_WIDTH);
            auto cap = adjust_sibling ? budget - MIN_WIDTH : budget - sibling->width();
            setFixedWidth(clamp(m_width, MIN_WIDTH, max(MIN_WIDTH, min(MAX_WIDTH, cap))));
            if (adjust_sibling)
                fit_notes_dock(*tab);
            return;
        }
        auto room = tab->width() - MIN_PAGE_WIDTH;
        setFixedWidth(clamp(m_width, MIN_WIDTH, max(MIN_WIDTH, min(MAX_WIDTH, room))));
    }

private:

    void save_width()
    {
        auto tabs = Application::settings().tab_settings();
        tabs.chat_panel_width = static_cast<u16>(m_width);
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
            fit_notes_dock(*m_tab);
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

    void move_to_tab()
    {
        auto* host = qobject_cast<BrowserWindow*>(window());
        if (!m_source || !m_view || !host || !host->can_change_tab_set() || !host->current_tab()
            || !isVisible() || epoch_presenting(*m_source) || host->is_private() == WebView::IsPrivate::Yes
            || m_view->is_private() == WebView::IsPrivate::Yes || &host->view() != m_source || !is_chat(m_view->url()))
            return;
        auto* chat = exchange(m_view, nullptr);
        layout()->removeWidget(chat);
        hide();
        setObjectName({});
        EpochTabHost::adopt(*host, *chat);
        close();
    }

    static bool is_chat(URL::URL const& url)
    {
        return url.scheme() == "about"sv && url.serialize_path() == "chat"sv;
    }

    QPointer<WebContentView> m_source;
    QPointer<QWidget> m_tab;
    QToolButton* m_close { nullptr };
    QToolButton* m_expand { nullptr };
    QWidget* m_grip { nullptr };
    qreal m_drag_right { 0 };
    int m_width { DEFAULT_WIDTH };
    WebContentView* m_view { nullptr };
    u64 m_subscription { 0 };
    bool m_opened { false };
};

void open_chat_dock(WebContentView& source, StringView context, bool summary)
{
    if (source.is_private() == WebView::IsPrivate::Yes || epoch_presenting(source))
        return;
    auto* tab = source.parentWidget();
    auto* row = tab ? qobject_cast<QBoxLayout*>(tab->layout()) : nullptr;
    auto* panel = ChatDock::find(tab);
    bool embed = row && row->indexOf(&source) == 0 && !Focus::hides_chat(source) && (panel || tab->width() >= 810);
    auto address = MUST(String::formatted("about:chat{}{}{}", context.is_empty() ? ""sv : "#context="sv, context, summary ? "&summary=1"sv : ""sv));
    auto url = URL::Parser::basic_parse(address);
    if (!url.has_value())
        return;
    if (!embed) {
        source.open_url_in_new_tab(*url, Web::HTML::ActivateTab::Yes);
        return;
    }
    if (tab->width() < ChatDock::MIN_PAGE_WIDTH + ChatDock::MIN_WIDTH * 2)
        close_notes_dock(*tab);
    if (!panel)
        panel = new ChatDock(*row, source);
    panel->open(*url);
}

void fit_chat_dock(QWidget& tab)
{
    if (auto* panel = ChatDock::find(&tab); panel && !panel->isHidden())
        panel->fit_width(false);
}

void close_chat_dock(QWidget& tab)
{
    if (auto* panel = ChatDock::find(&tab)) {
        panel->hide();
        panel->close();
    }
}

void toggle_chat_dock(WebContentView& source)
{
    if (epoch_presenting(source))
        return;
    if (Focus::hides_chat(source))
        return show_epoch_notice(source, "Chat panels are hidden during focus");
    if (auto* panel = ChatDock::find(source.parentWidget())) {
        panel->hide();
        panel->close();
        return;
    }
    open_chat_dock(source);
}

static QIcon chat_toolbar_icon(QColor color)
{
    QIcon result;
    QPainterPath bubble;
    bubble.moveTo(5.25, 2.75);
    bubble.lineTo(12.75, 2.75);
    bubble.arcTo(9.75, 2.75, 6.0, 6.0, 90, -90);
    bubble.lineTo(15.75, 9.5);
    bubble.arcTo(9.75, 6.5, 6.0, 6.0, 0, -90);
    bubble.lineTo(6.75, 12.5);
    bubble.lineTo(3.0, 15.5);
    bubble.lineTo(3.75, 12.25);
    bubble.quadTo(2.25, 11.75, 2.25, 9.5);
    bubble.lineTo(2.25, 5.75);
    bubble.arcTo(2.25, 2.75, 6.0, 6.0, 180, -90);
    bubble.closeSubpath();

    for (auto scale : ICON_DEVICE_PIXEL_RATIOS) {
        QPixmap pixmap(18 * scale, 18 * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(bubble);
        painter.end();
        result.addPixmap(pixmap);
    }
    return result;
}

void update_epoch_chat_icon(QWidget& toolbar)
{
    if (auto* action = toolbar.findChild<QAction*>("epochToggleChat", Qt::FindDirectChildrenOnly)) {
        auto palette = Theme::chrome_palette(toolbar);
        action->setIcon(chat_toolbar_icon(Theme::chrome(palette).icon));
    }
}

QAction& epoch_chat_action(QWidget& toolbar)
{
    auto* action = new QAction("Chat", &toolbar);
    action->setObjectName("epochToggleChat");
    update_epoch_chat_icon(toolbar);
    action->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
    action->setToolTip(QString("Chat (%1)").arg(action->shortcut().toString(QKeySequence::NativeText)));
    QObject::connect(action, &QAction::triggered, &toolbar, [&toolbar] {
        if (auto* window = qobject_cast<BrowserWindow*>(toolbar.window()); window && window->current_tab() && window->current_tab()->is_loaded())
            toggle_chat_dock(window->view());
    });
    toolbar.addAction(action);
    return *action;
}

}
