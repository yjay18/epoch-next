/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Home.h>
#include <Epoch/Looks.h>
#include <Epoch/SpaceSwitcher.h>
#include <Epoch/Spaces.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QAbstractButton>
#include <QApplication>
#include <QDynamicPropertyChangeEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QToolButton>

namespace Ladybird {

bool open_epoch_landing(BrowserWindow& window, StringView address)
{
    if (!window.current_tab())
        return false;
    bool private_window = window.is_private() == WebView::IsPrivate::Yes;
    if (private_window && address != "about:newtab"sv) {
        show_epoch_notice(window.view(), "Open dashboards in a regular window");
        return true;
    }

    // Only browser-owned destinations are candidates. Never wake a background
    // renderer or copy an external address just to find the Home tab.
    JsonArray pages;
    QVector<QPointer<Tab>> tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        auto url = tab->url();
        if (url.scheme() != "about"sv || !url.serialize_path().is_one_of("newtab"sv, "dashboard"sv))
            continue;
        auto raw = url.serialize();
        if (raw.bytes().size() > 256)
            continue;
        JsonObject page;
        page.set("address"sv, AK::move(raw));
        page.set("recent"sv, tab->property("epochVisited").toULongLong());
        pages.must_append(AK::move(page));
        tabs.append(tab);
    }
    JsonObject request;
    request.set("private"sv, private_window);
    request.set("target"sv, MUST(String::from_utf8(address)));
    if (address == "about:newtab"sv)
        request.set("home"sv, epoch_home_address(window.is_private(), HomeArrival::Home).serialize());
    request.set("pages"sv, AK::move(pages));
    auto result = Epoch::answer("spaces:landing"sv, AK::move(request));
    if (!result.has_value() || !result->is_object() || !result->as_object().has_string("address"sv)) {
        show_epoch_notice(window.view(), "Open Home again");
        return true;
    }

    auto const& plan = result->as_object();
    if (auto i = plan.get_integer<int>("index"sv); i.has_value() && *i >= 0 && *i < tabs.size() && tabs[*i]) {
        auto slot = window.tab_index(tabs[*i]);
        if (slot < 0)
            return true;
        window.activate_tab(slot);
        if (plan.get_bool("timer"sv) == true && window.current_tab() == tabs[*i])
            ThemedPage::request_focus(window.view());
    } else {
        auto url = URL::Parser::basic_parse(*plan.get_string("address"sv));
        if (!url.has_value() || url->scheme() != "about"sv)
            return true;
        window.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    }
    if (plan.get_bool("focus"sv).value_or(false) && window.current_tab()) {
        auto* tab = window.current_tab();
        QTimer::singleShot(0, tab, [tab, owner = QPointer<BrowserWindow>(&window)] {
            if (owner && owner->current_tab() == tab && tab->url().scheme() == "about"sv && tab->url().serialize_path() == "newtab"sv)
                tab->focus_location_editor();
        });
    }
    return true;
}

namespace {

QColor space_color(QString const& color)
{
    auto dark = Theme::is_dark();
    if (color == "moss")
        return QColor(dark ? "#85ba9e" : "#437b5f");
    if (color == "blue")
        return QColor(dark ? "#79bbec" : "#366f9e");
    if (color == "violet")
        return QColor(dark ? "#bba4ef" : "#7657b2");
    if (color == "rose")
        return QColor(dark ? "#ed91ac" : "#b54569");
    if (color == "amber")
        return QColor(dark ? "#f5be62" : "#996719");
    return QColor(dark ? "#fa8757" : "#ba4516");
}

QIcon menu_icon(QColor const& ink, bool live)
{
    QIcon result;
    for (int scale : { 1, 2 }) {
        QPixmap image(16 * scale, 16 * scale);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(ink, 1.6));
        if (live)
            painter.setBrush(ink);
        painter.drawEllipse(QPointF(8, 8), 4.5, 4.5);
        painter.end();
        result.addPixmap(image);
    }
    return result;
}

class SpaceButton final : public QAbstractButton {
public:
    explicit SpaceButton(QWidget& parent)
        : QAbstractButton(&parent)
    {
        setObjectName("epochSpacesButton");
        setFixedSize(28, 26);
        setAccessibleName("Switch Spaces");
        setToolTip("Switch Spaces");
        setFocusPolicy(Qt::StrongFocus);
        connect(this, &QAbstractButton::clicked, this, [this] { open_menu(); });
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        auto const& colors = Theme::chrome(*this);
        auto active = !window()->property("epochSpaceRevision").toString().isEmpty();
        auto ink = active ? space_color(window()->property("epochSpaceColor").toString()) : colors.icon;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(hasFocus() ? QPen(ink, 1) : QPen(Qt::NoPen));
        if (underMouse() || isDown() || m_menu)
            painter.setBrush(colors.strip_hover);
        else if (active) {
            QColor background = ink;
            background.setAlpha(25);
            painter.setBrush(background);
        }
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(ink, 1.45, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.translate(width() / 2., height() / 2.);
        QPainterPath layers;
        layers.moveTo(-8, -3);
        layers.lineTo(0, -7);
        layers.lineTo(8, -3);
        layers.lineTo(0, 1);
        layers.closeSubpath();
        for (auto y : { 0., 3. }) {
            layers.moveTo(-7.5, y);
            layers.lineTo(0, y + 4);
            layers.lineTo(7.5, y);
        }
        painter.drawPath(layers);
    }

    void open_menu()
    {
        auto* host = qobject_cast<BrowserWindow*>(window());
        if (!host || !host->current_tab() || host->is_private() == WebView::IsPrivate::Yes || m_menu)
            return;
        JsonArray live;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* other = qobject_cast<BrowserWindow*>(widget);
            if (!other || other->is_private() == WebView::IsPrivate::Yes || other->is_window_close_approved())
                continue;
            if (auto revision = other->property("epochSpaceRevision").toString(); !revision.isEmpty())
                live.must_append(ak_string_from_qstring(revision));
        }
        JsonObject fields;
        fields.set("open"sv, AK::move(live));
        fields.set("current"sv, ak_string_from_qstring(host->property("epochSpaceRevision").toString()));
        fields.set("private"sv, false);
        auto result = Epoch::answer("spaces:switcher"sv, AK::move(fields));
        if (!result.has_value() || !result->is_object() || !result->as_object().has_array("items"sv)) {
            show_epoch_notice(host->view(), "Saved Spaces are unavailable");
            return;
        }

        auto* menu = new QMenu(this);
        m_menu = menu;
        menu->setObjectName("epochSpaceMenu");
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setMinimumWidth(222);
        connect(menu, &QMenu::aboutToHide, this, [this, menu] {
            m_menu.clear();
            menu->deleteLater();
            update();
        });
        auto add = [host, menu](QString const& title, StringView command) {
            auto* action = menu->addAction(title);
            action->setObjectName(qstring_from_ak_string(MUST(String::from_utf8(command))));
            connect(action, &QAction::triggered, host, [host, command] {
                if (host->current_tab() && host->current_tab()->is_loaded())
                    handle_epoch_command(host->view(), command);
            });
        };
        add("Go to Home", "/home"sv);
        add("Dashboards", "/dash"sv);
        menu->addSeparator();
        auto const& data = result->as_object();
        auto rows = data.get_array("items"sv);
        for (auto const& value : rows->values()) {
            auto const& item = value.as_object();
            auto title = qstring_from_ak_string(item.get_string("name"sv).value());
            auto current = item.get_bool("current"sv).value_or(false);
            auto live = item.get_bool("running"sv).value_or(false);
            auto color = space_color(qstring_from_ak_string(item.get_string("color"sv).value()));
            auto* action = menu->addAction(menu_icon(color, live), title.replace("&", "&&"));
            action->setObjectName("epochChooseSpace");
            action->setIconVisibleInMenu(true);
            action->setCheckable(current);
            action->setChecked(current);
            action->setEnabled(!current);
            action->setToolTip(current ? "This window" : live ? "Switch to the open window"
                                                              : "Open in a new window");
            JsonObject selection;
            selection.set("id"sv, item.get_string("id"sv).value());
            selection.set("revision"sv, item.get_string("revision"sv).value());
            connect(action, &QAction::triggered, host, [host, selection] {
                if (!host->current_tab() || host->is_private() == WebView::IsPrivate::Yes)
                    return;
                auto state = Epoch::answer("spaces:open"sv, selection);
                if (!state.has_value() || !state->is_object() || !state->as_object().has_object("space"sv)
                    || !open_epoch_space(*state->as_object().get_object("space"sv), ShowWindow::Yes))
                    show_epoch_notice(host->view(), "That Space changed. Open the list again.");
            });
        }
        if (!rows->is_empty())
            menu->addSeparator();
        if (data.get_bool("canCreate"sv).value_or(false))
            add("New Space…", "/space new"sv);
        if (data.get_bool("canRename"sv).value_or(false))
            add("Rename Space…", "/space rename"sv);
        add("Manage Spaces…", "/spaces"sv);
        menu->popup(mapToGlobal(QPoint(0, height() + 4)));
        update();
    }

    QPointer<QMenu> m_menu;
};

class SpaceSwitcher final : public QWidget {
public:
    explicit SpaceSwitcher(QWidget& parent)
        : QWidget(&parent)
        , m_button(*this)
        , m_label(this)
    {
        setObjectName("epochSpaceSwitcher");
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(2, 0, 2, 0);
        layout->setSpacing(1);
        layout->addWidget(&m_button);
        layout->addWidget(&m_label);
        m_label.setObjectName("epochSpaceHome");
        m_label.setAutoRaise(true);
        m_label.setFocusPolicy(Qt::StrongFocus);
        m_label.setFixedHeight(26);
        auto font = this->font();
        font.setPixelSize(12);
        font.setWeight(QFont::DemiBold);
        m_label.setFont(font);
        setFixedHeight(26);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        connect(&m_label, &QAbstractButton::clicked, this, [this] {
            if (auto* host = qobject_cast<BrowserWindow*>(window()); host && host->current_tab())
                open_epoch_landing(*host, "about:newtab"sv);
        });
    }

    void place(QWidget& container, bool vertical, bool expanded)
    {
        if (parentWidget() != &container)
            setParent(&container);
        if (m_host != window()) {
            if (m_host)
                m_host->removeEventFilter(this);
            m_host = window();
            m_host->installEventFilter(this);
        }
        m_vertical = vertical;
        m_expanded = expanded;
        refresh();
        show();
    }

private:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == m_host) {
            if (event->type() == QEvent::DynamicPropertyChange) {
                if (static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "epochSpaceRevision")
                    refresh();
            } else if (event->type() == QEvent::Resize && !m_vertical && (m_host->width() >= 770) != m_wide) {
                refresh();
            }
        }
        return QWidget::eventFilter(object, event);
    }

    void refresh()
    {
        m_wide = m_host->width() >= 770;
        auto label = m_host->property("epochSpaceName").toString();
        bool show_label = !label.isEmpty() && (m_vertical ? m_expanded : m_wide);
        m_button.setToolTip(label.isEmpty() ? "Switch Spaces" : QString("Switch Spaces · %1").arg(label));
        m_button.update();
        m_label.setVisible(show_label);
        if (show_label) {
            auto text = m_label.fontMetrics().elidedText(label, Qt::ElideRight, m_vertical ? 92 : 108);
            m_label.setText(text.replace("&", "&&"));
            m_label.setAccessibleName(QString("Home in %1").arg(label));
            m_label.setToolTip(QString("Go to Home in %1").arg(label));
        }
        updateGeometry();
    }

    SpaceButton m_button;
    QToolButton m_label;
    QPointer<QWidget> m_host;
    bool m_vertical { false };
    bool m_expanded { false };
    bool m_wide { false };
};

}

QWidget* create_space_switcher(QWidget& parent)
{
    return new SpaceSwitcher(parent);
}

void place_space_switcher(QWidget& switcher, QWidget& parent, bool vertical, bool expanded)
{
    static_cast<SpaceSwitcher&>(switcher).place(parent, vertical, expanded);
}

}
