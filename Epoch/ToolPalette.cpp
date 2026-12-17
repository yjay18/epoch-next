/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Presentation.h>
#include <Epoch/SplitView.h>
#include <Epoch/ToolPalette.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/MuteState.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QShortcut>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

namespace {

QIcon launcher_icon(QColor color)
{
    QIcon result;
    for (auto scale : ICON_DEVICE_PIXEL_RATIOS) {
        QPixmap pixmap(18 * scale, 18 * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color, 1.5));
        for (auto at : { QPointF(1.7, 1.7), QPointF(1.7, 10.7), QPointF(10.7, 10.7) })
            painter.drawRoundedRect(QRectF(at, QSizeF(5.6, 5.6)), 1.65, 1.65);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawEllipse(QPointF(13.45, 4.5), 3.35, 3.35);
        painter.end();
        result.addPixmap(pixmap);
    }
    return result;
}

QString field(JsonObject const& data, StringView name)
{
    return qstring_from_ak_string(data.get_string(name).value_or(String {}));
}

QString display_shortcut(QString const& keys)
{
    return QKeySequence::fromString(keys, QKeySequence::PortableText).toString(QKeySequence::NativeText);
}

JsonObject request(BrowserWindow& window, StringView method, QString const& query = {}, QString const& section = {}, QString const& command = {}, int slot = 0)
{
    auto* tab = window.current_tab();
    if (!tab || !tab->is_loaded())
        return {};
    auto const& url = tab->view().url();
    JsonObject fields;
    fields.set("private"sv, window.is_private() == WebView::IsPrivate::Yes);
    fields.set("page"sv, url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials());
    fields.set("pinned"sv, tab->is_pinned());
    fields.set("paired"sv, epoch_has_split(*tab));
    fields.set("muted"sv, tab->view().page_mute_state() == Web::HTML::MuteState::Muted);
    fields.set("tabs"sv, window.tab_count());
    fields.set("query"sv, ak_string_from_qstring(query));
    fields.set("section"sv, ak_string_from_qstring(section));
    fields.set("command"sv, ak_string_from_qstring(command));
    fields.set("slot"sv, slot);
    auto reply = Epoch::answer(method, move(fields));
    if (reply.has_value() && reply->is_object())
        return reply->as_object();
    return {};
}

// Never put the palette's text into general navigation. The only possible
// destinations are a registered command and its fixed internal page.
void execute(BrowserWindow& window, String const& command)
{
    if (!window.current_tab() || !window.current_tab()->is_loaded())
        return;
    if (handle_epoch_command(window.view(), command))
        return;
    auto item = Epoch::resolve_bar_input(command);
    if (!item.has_value())
        return;
    auto url = URL::Parser::basic_parse(item->url);
    if (url.has_value() && url->scheme() == "about"sv && !window.activate_tab_with_url(*url, URL::ExcludeFragment::No))
        window.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
}

enum Role {
    Name = Qt::UserRole,
    Hint,
    Slot,
    Group,
    Usable,
    Binding,
};

class CommandRow final : public QStyledItemDelegate {
public:
    explicit CommandRow(QObject* parent)
        : QStyledItemDelegate(parent)
    {
        auto dark = Theme::is_dark();
        auto insert = [&](QString const& name, ChromeIcon icon, QColor ink) {
            m_icons.insert(name, create_chrome_icon(icon, ink));
        };
        auto green = dark ? QColor("#90d9bd") : QColor("#217564");
        auto blue = dark ? QColor("#97c7ff") : QColor("#3262a5");
        auto violet = dark ? QColor("#d3b6ff") : QColor("#7751a6");
        insert("Read", ChromeIcon::Document, green);
        insert("Tabs", ChromeIcon::AllTabs, blue);
        insert("Create", ChromeIcon::Document, violet);
        insert("Chat", ChromeIcon::Feedback, Theme::accent());
        insert("Media", ChromeIcon::Volume, dark ? QColor("#ffb8a9") : QColor("#a74831"));
        insert("Browser", ChromeIcon::SiteSettings, Theme::panel().body);
        insert("/reading save", ChromeIcon::Download, green);
        insert("/listen", ChromeIcon::Volume, green);
        insert("/read aloud", ChromeIcon::Volume, green);
        insert("/compare", ChromeIcon::SidebarRight, green);
        insert("/recall", ChromeIcon::Search, green);
        insert("/do", ChromeIcon::Globe, green);
        insert("/routines", ChromeIcon::Reload, green);
        insert("/trail", ChromeIcon::Network, green);
        insert("/highlights", ChromeIcon::Star, green);
        insert("/tabs", ChromeIcon::Search, blue);
        insert("/sleep", ChromeIcon::Moon, blue);
        insert("/split", ChromeIcon::Sidebar, blue);
        insert("/sidebar", ChromeIcon::SidebarRight, blue);
        insert("/group", ChromeIcon::Folder, blue);
        insert("/new tab", ChromeIcon::NewTab, blue);
        insert("/close", ChromeIcon::Close, blue);
        insert("/draw", ChromeIcon::Image, violet);
        insert("/mute", ChromeIcon::VolumeMuted, Theme::panel().body);
        insert("/bookmarks", ChromeIcon::Bookmarks, Theme::panel().body);
        insert("/downloads", ChromeIcon::Download, Theme::panel().body);
        insert("/find", ChromeIcon::Search, Theme::panel().body);
        insert("/home", ChromeIcon::Home, Theme::panel().body);
        m_icons.insert("/dash", launcher_icon(violet));
        m_star = create_chrome_icon(ChromeIcon::StarFilled, Theme::accent());
    }

    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return { 250, 55 }; }

    void paint(QPainter* painter, QStyleOptionViewItem const& opt, QModelIndex const& index) const override
    {
        auto const& colors = Theme::panel();
        painter->save();
        painter->translate(opt.rect.topLeft());
        int width = opt.rect.width();
        painter->setRenderHint(QPainter::Antialiasing);
        bool selected = opt.state.testFlag(QStyle::State_Selected);
        if (selected || opt.state.testFlag(QStyle::State_MouseOver)) {
            auto fill = selected ? Theme::accent() : colors.body;
            fill.setAlpha(selected ? 30 : 14);
            painter->setBrush(fill);
            painter->setPen(Qt::NoPen);
            painter->drawRoundedRect(QRectF(1, 1, width - 2, 53), 10, 10);
        }
        auto usable = index.data(Usable).toBool();
        int slot = index.data(Slot).toInt();
        auto group = index.data(Group).toString();
        auto key = index.data(Name).toString();
        if (key == "/visualizer") {
            painter->setPen(QPen(Theme::accent(), 2.2, Qt::SolidLine, Qt::RoundCap));
            int x = 16;
            for (int height : { 2, 5, 8, 4, 2 }) {
                painter->drawLine(x, 27 - height, x, 27 + height);
                x += 4;
            }
        } else {
            m_icons.value(key, m_icons.value(group)).paint(painter, QRect(14, 18, 19, 19));
        }
        auto font = Epoch::mono_font();
        font.setPixelSize(12);
        painter->setFont(font);
        auto key_width = painter->fontMetrics().horizontalAdvance(key);
        auto right = width - 15;
        if (width > 424) {
            right -= key_width;
            painter->setPen(selected ? Theme::accent() : colors.muted);
            painter->drawText(right, 32, key);
            right -= 15;
        }
        if (slot) {
            m_star.paint(painter, QRect(right - 15, 20, 15, 15));
            right -= 23;
        }
        auto space = qMax(0, right - 46);
        font = Epoch::sans_font();
        font.setPixelSize(14);
        font.setWeight(QFont::DemiBold);
        painter->setFont(font);
        painter->setPen(usable ? colors.text : colors.muted);
        painter->drawText(46, 23, painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, space));
        font.setPixelSize(12);
        font.setWeight(QFont::Normal);
        painter->setFont(font);
        painter->setPen(colors.muted);
        painter->drawText(46, 41, painter->fontMetrics().elidedText(index.data(Hint).toString(), Qt::ElideRight, space));
        painter->restore();
    }

private:
    QHash<QString, QIcon> m_icons;
    QIcon m_star;
};

class Palette final : public QDialog {
public:
    explicit Palette(BrowserWindow& window)
        : QDialog(&window, Qt::Dialog | Qt::FramelessWindowHint)
        , m_window(&window)
        , m_source(window.current_tab())
        , m_address(window.view().url())
    {
        setObjectName("epochToolPalette");
        setWindowTitle("Epoch Next tools");
        setWindowModality(Qt::WindowModal);
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        auto available = window.screen()->availableGeometry();
        resize(qMin(674, available.width() - 24), qMin(597, available.height() - 40));
        auto const& colors = Theme::panel();
        auto* frame = new QFrame(this);
        frame->setObjectName("epochToolCard");
        auto* surround = new QVBoxLayout(this);
        surround->setContentsMargins(0, 0, 0, 0);
        surround->addWidget(frame);
        auto* layout = new QVBoxLayout(frame);
        layout->setContentsMargins(12, 12, 12, 11);
        layout->setSpacing(8);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(13, 2, 6, 2);
        header->setSpacing(11);
        auto* mark = new QLabel;
        mark->setPixmap(launcher_icon(Theme::accent()).pixmap(20, 20));
        header->addWidget(mark);
        m_search = new QLineEdit;
        m_search->setObjectName("epochToolSearch");
        m_search->setAccessibleName("Find a tool");
        m_search->setPlaceholderText("Find a tool or type a command");
        m_search->setFrame(false);
        m_search->setMaxLength(2048);
        m_search->setClearButtonEnabled(true);
        m_search->installEventFilter(this);
        header->addWidget(m_search, 1);
        auto* close = new QPushButton("Esc");
        close->setObjectName("epochToolClose");
        close->setAccessibleName("Close Epoch Next tools");
        close->setAutoDefault(false);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        header->addWidget(close);
        layout->addLayout(header);
        m_filters = new QHBoxLayout;
        m_filters->setContentsMargins(5, 0, 5, 0);
        m_filters->setSpacing(4);
        layout->addLayout(m_filters);
        m_list = new QListWidget;
        m_list->setObjectName("epochTools");
        m_list->setAccessibleName("Available tools");
        m_list->setFrameShape(QFrame::NoFrame);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_list->setUniformItemSizes(true);
        m_list->setMouseTracking(true);
        m_list->setItemDelegate(new CommandRow(m_list));
        m_list->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(m_list, 1);
        m_empty = new QLabel("No tools found\nTry a shorter search or a different category.");
        m_empty->setAlignment(Qt::AlignCenter);
        m_empty->setWordWrap(true);
        layout->addWidget(m_empty, 1);
        auto* footer = new QHBoxLayout;
        footer->setContentsMargins(6, 0, 6, 0);
        footer->setSpacing(6);
        m_status = new QLabel;
        m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        m_status->setTextFormat(Qt::PlainText);
        footer->addWidget(m_status, 1);
        m_star = new QPushButton;
        m_star->setObjectName("epochToolStar");
        m_star->setAutoDefault(false);
        m_star->setToolTip(QString("Save up to six favorites · %1").arg(display_shortcut("Ctrl+D")));
        connect(m_star, &QPushButton::clicked, this, [this] { toggle_star(); });
        footer->addWidget(m_star);
        m_run = new QPushButton("Open    ↵");
        m_run->setObjectName("epochToolRun");
        m_run->setAutoDefault(false);
        connect(m_run, &QPushButton::clicked, this, [this] { launch(); });
        footer->addWidget(m_run);
        layout->addLayout(footer);

        setStyleSheet(QStringLiteral(R"CSS(
            QFrame#epochToolCard { background:%1; border:1px solid %2; border-radius:17px }
            QLineEdit#epochToolSearch { font-size:19px; color:%3; background:transparent; min-height:35px; border:0 }
            QListWidget#epochTools { border:0; background:transparent; outline:none }
            QScrollBar:vertical { width:7px; background:%1; border:none; margin:0 }
            QScrollBar::handle:vertical { background:%7; border-radius:3px; min-height:24px }
            QScrollBar::handle:vertical:hover { background:%4 }
            QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; border:none }
            QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:%1 }
            QLabel { color:%4; font-size:12px; background:transparent }
            QPushButton { color:%4; font-size:13px; font-weight:500; background:transparent; border-radius:8px; border:1px solid transparent; padding:6px 11px }
            QPushButton:hover { background:%5; color:%3 }
            QPushButton:checked { color:%1; background:%3 }
            QPushButton#epochToolClose { font-size:11px; border:1px solid %2; padding:4px 7px; border-radius:6px }
            QPushButton#epochToolRun { color:white; background:%6; font-weight:600; padding:7px 16px }
            QPushButton#epochToolRun:disabled { color:%4; background:%5 }
            QPushButton:focus { border-color:%6 }
        )CSS")
                .arg(colors.surface.name(), colors.edge.name(QColor::HexArgb), colors.text.name(), colors.muted.name(), colors.control.name(QColor::HexArgb), Theme::accent_fill().name(), colors.separator.name()));
        auto palette = m_search->palette();
        palette.setColor(QPalette::PlaceholderText, colors.muted);
        m_search->setPalette(palette);
        connect(m_search, &QLineEdit::textChanged, this, [this] { refresh(); });
        connect(m_search, &QLineEdit::returnPressed, this, [this] { launch(); });
        connect(m_list, &QListWidget::itemClicked, this, [this] { launch(); });
        connect(m_list, &QListWidget::currentRowChanged, this, [this] { update_footer(); });
        connect(m_source, &Tab::url_changed, this, &QDialog::reject);
        connect(m_source, &QObject::destroyed, this, &QDialog::reject);
        new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_D), this, [this] { toggle_star(); });
        new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), this, [this] { m_search->setFocus(); m_search->selectAll(); });
        for (int i = 0; i < 6; ++i)
            new QShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), this, [this, i] { launch(i + 1); });
        refresh();
    }

    void open_palette()
    {
        show();
        m_search->setFocus();
    }

private:
    bool current() const
    {
        return m_window && m_source && m_window->current_tab() == m_source && m_source->is_loaded() && m_source->view().url() == m_address;
    }

    void toggle_star()
    {
        if (!current() || !m_star->isVisible() || !m_list->currentItem())
            return;
        auto command = m_list->currentItem()->data(Name).toString();
        auto reply = request(*m_window, "bar:tools:star"sv, {}, {}, command);
        if (!reply.get_bool("ok"sv).value_or(false))
            return message(field(reply, "message"sv));
        refresh(command);
        m_search->setFocus();
    }

    void message(QString const& text)
    {
        m_status->setText(m_status->fontMetrics().elidedText(text, Qt::ElideRight, qMax(100, m_status->width())));
        m_status->setToolTip(text);
    }

    void update_footer()
    {
        auto* row = m_list->currentItem();
        auto slot = row ? row->data(Slot).toInt() : 0;
        m_run->setEnabled(row && row->data(Usable).toBool());
        m_star->setVisible(row && m_can_star);
        m_star->setIcon(create_chrome_icon(slot ? ChromeIcon::StarFilled : ChromeIcon::Star, slot ? Theme::accent() : Theme::panel().body));
        m_star->setText(slot ? "Unstar" : "Star");
        QString subtitle = "↑ ↓   Navigate";
        if (row && !row->data(Usable).toBool())
            subtitle = row->data(Hint).toString();
        else if (slot)
            subtitle = QString("Favorite %1    ·    %2 in Epoch Next tools").arg(slot).arg(display_shortcut(QString("Ctrl+%1").arg(slot)));
        else if (row && !row->data(Binding).toString().isEmpty())
            subtitle = QString("Browser shortcut    %1").arg(display_shortcut(row->data(Binding).toString()));
        else if (m_can_star && row)
            subtitle += "      " + display_shortcut("Ctrl+D") + "   Star";
        if (!row)
            subtitle = "Only local commands are searched";
        m_status->setText(subtitle);
        m_status->setToolTip({});
    }

    void launch(int slot = 0)
    {
        if (!current())
            return reject();
        if (!slot && !m_list->currentItem())
            return;
        auto name = slot ? QString {} : m_list->currentItem()->data(Name).toString();
        auto reply = request(*m_window, slot ? "bar:tools:slot"sv : "bar:tools:run"sv, m_search->text(), {}, name, slot);
        auto command = reply.get_string("command"sv);
        if (!command.has_value())
            return message(field(reply, "message"sv));
        // Let the modal dialog release focus before opening a second panel.
        QTimer::singleShot(0, m_window, [window = m_window, tab = m_source, address = m_address, command = command.release_value()] {
            if (window && tab && window->current_tab() == tab && tab->is_loaded() && tab->view().url() == address)
                execute(*window, command);
        });
        accept();
    }

    void add_filter(QString const& title, QString const& section)
    {
        auto* button = new QPushButton(title);
        button->setObjectName("epochTools" + title);
        button->setAutoDefault(false);
        button->setCheckable(true);
        button->setChecked(section == m_section);
        connect(button, &QPushButton::clicked, this, [this, section, button] {
            m_section = section;
            for (auto* filter : m_sections)
                filter->setChecked(filter == button);
            m_search->setFocus();
            refresh();
        });
        m_sections.push_back(button);
        m_filters->addWidget(button);
    }

    void refresh(QString const& keep = {})
    {
        if (!current())
            return reject();
        auto response = request(*m_window, "bar:tools:list"sv, m_search->text(), m_section);
        m_can_star = response.get_bool("canStar"sv).value_or(false);
        if (m_sections.isEmpty()) {
            add_filter("All", {});
            if (auto sections = response.get_array("sections"sv); sections.has_value()) {
                for (auto const& group : sections->values()) {
                    auto name = qstring_from_ak_string(group.as_string());
                    add_filter(name, name);
                }
            }
            m_filters->addStretch();
        }
        m_list->clear();
        int at = 0;
        if (auto rows = response.get_array("items"sv); rows.has_value()) {
            for (auto const& value : rows->values()) {
                auto const& item = value.as_object();
                auto key = field(item, "name"sv);
                auto* row = new QListWidgetItem(field(item, "title"sv), m_list);
                row->setData(Name, key);
                row->setData(Group, field(item, "section"sv));
                row->setData(Hint, field(item, "hint"sv));
                row->setData(Slot, item.get_u32("slot"sv).value_or(0));
                row->setData(Usable, item.get_bool("enabled"sv).value_or(false));
                row->setData(Binding, field(item, "keys"sv));
                row->setData(Qt::AccessibleDescriptionRole, field(item, "hint"sv) + "  " + key);
                if (key == keep)
                    at = m_list->count() - 1;
            }
        }
        m_list->setVisible(m_list->count() > 0);
        m_empty->setVisible(m_list->count() == 0);
        m_list->setCurrentRow(at);
        if (m_list->currentItem())
            m_list->scrollToItem(m_list->currentItem());
        update_footer();
        if (auto warning = field(response, "warning"sv); !warning.isEmpty())
            message(warning);
        if (auto error = field(response, "message"sv); !error.isEmpty())
            message(error);
    }

    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == m_search && event->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(event);
            int delta = 0;
            switch (key->key()) {
            case Qt::Key_Up:
                delta = -1;
                break;
            case Qt::Key_Down:
                delta = 1;
                break;
            case Qt::Key_PageUp:
                delta = -qMax(1, m_list->height() / 55);
                break;
            case Qt::Key_PageDown:
                delta = qMax(1, m_list->height() / 55);
                break;
            default:
                break;
            }
            if (delta && m_list->count()) {
                int target = m_list->currentRow() + delta;
                if (qAbs(delta) == 1)
                    target = (target + m_list->count()) % m_list->count();
                m_list->setCurrentRow(qBound(0, target, m_list->count() - 1));
                return true;
            }
        }
        return QDialog::eventFilter(object, event);
    }

    QPointer<BrowserWindow> m_window;
    QPointer<Tab> m_source;
    URL::URL m_address;
    QLineEdit* m_search { nullptr };
    QListWidget* m_list { nullptr };
    QLabel* m_empty { nullptr };
    QLabel* m_status { nullptr };
    QPushButton* m_star { nullptr };
    QPushButton* m_run { nullptr };
    QHBoxLayout* m_filters { nullptr };
    QList<QPushButton*> m_sections;
    QString m_section;
    bool m_can_star { false };
};

}

void update_epoch_tools_icon(QWidget& toolbar)
{
    if (auto* action = toolbar.findChild<QAction*>("epochOpenTools", Qt::FindDirectChildrenOnly)) {
        auto palette = Theme::chrome_palette(toolbar);
        action->setIcon(launcher_icon(Theme::is_private(palette) ? Theme::chrome(palette).text : Theme::accent()));
    }
}

QAction& epoch_tools_action(QWidget& toolbar)
{
    auto* action = new QAction("Epoch Next tools", &toolbar);
    action->setObjectName("epochOpenTools");
    update_epoch_tools_icon(toolbar);
    action->setShortcuts({ QKeySequence(Qt::CTRL | Qt::Key_K), QKeySequence(Qt::CTRL | Qt::Key_Slash) });
    action->setToolTip(QString("Epoch Next tools (%1)").arg(action->shortcut().toString(QKeySequence::NativeText)));
    QObject::connect(action, &QAction::triggered, &toolbar, [&toolbar] {
        if (auto* window = qobject_cast<BrowserWindow*>(toolbar.window()))
            show_epoch_tools(*window);
    });
    toolbar.addAction(action);
    return *action;
}

void show_epoch_tools(BrowserWindow& window)
{
    if (epoch_presenting(window) || !window.current_tab() || !window.current_tab()->is_loaded())
        return;
    if (auto* existing = window.findChild<QDialog*>("epochToolPalette"); existing && existing->isVisible()) {
        existing->activateWindow();
        return;
    }
    auto* palette = new Palette(window);
    palette->open_palette();
}

}
