/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/RecentTabs.h>
#include <Epoch/SplitView.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QUrl>

namespace Ladybird {

namespace {

#if defined(AK_OS_MACOS)
constexpr auto control = Qt::MetaModifier;
constexpr auto control_key = Qt::Key_Meta;
#else
constexpr auto control = Qt::ControlModifier;
constexpr auto control_key = Qt::Key_Control;
#endif

constexpr int header = 44;
constexpr int row_height = 54;
constexpr int footer = 36;

class Switcher;
QPointer<Switcher> active;

class Switcher final : public QWidget {
public:
    explicit Switcher(BrowserWindow& window)
        : QWidget(&window.view())
        , m_window(&window)
        , m_origin(window.current_tab())
        , m_view(&window.view())
    {
        setObjectName("epochRecentTabs");
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_NoMousePropagation);
        setAttribute(Qt::WA_ShowWithoutActivating);
        connect(&m_idle, &QTimer::timeout, this, [this] { finish(true); });
        m_idle.setSingleShot(true);
        m_idle.setTimerType(Qt::PreciseTimer);
    }

    bool belongs_to(BrowserWindow& window) const { return &window == m_window; }
    bool owns(Tab& tab) const { return &tab == m_origin; }
    bool on_surface(QWidget& widget) const { return &widget == m_view || &widget == m_window; }

    bool begin(bool reverse)
    {
        JsonArray times;
        for (int i = 0; i < m_window->tab_count(); ++i)
            times.must_append(static_cast<u64>(m_window->tab_at(i)->property("epochVisited").toULongLong()));
        JsonObject request;
        request.set("active"sv, m_window->tab_index(m_origin));
        request.set("times"sv, AK::move(times));
        auto plan = Epoch::answer("recent:order"sv, AK::move(request));
        if (!plan.has_value() || !plan->is_object())
            return false;
        auto const& data = plan->as_object();
        for (auto const& index : data.get_array("order"sv)->values()) {
            int slot = index.as_integer<int>();
            if (slot < 0 || slot >= m_window->tab_count())
                return false;
            m_order.append(m_window->tab_at(slot));
        }
        m_idle.setInterval(data.get_integer<int>("idle"sv).value());
        // Quick Control-Tab needs no overlay, page snapshot, focus change or
        // new compositor surface. A held key reveals the existing native list.
        QTimer::singleShot(data.get_integer<int>("delay"sv).value(), this, [this] {
            if (m_done)
                return;
            if (!select(m_reverse, true))
                return finish(false);
            if (m_view->height() < header + row_height + footer + 8 || m_view->width() < 215)
                return;
            m_view->add_floating_surface(*this, WebContentView::FloatingSurfaceStay::UntilDismissed);
            m_attached = true;
            show();
            raise();
        });
        return select(reverse, false);
    }

    bool select(bool reverse, bool staying)
    {
        if (m_done || !m_window || !m_origin || !m_view || m_window->current_tab() != m_origin
            || epoch_presenting(*m_window) || m_window->fullscreen_mode().is_api_fullscreen())
            return false;
        JsonArray gone;
        for (int i = 0; i < m_order.size(); ++i) {
            if (!m_order[i] || m_order[i]->window() != m_window) {
                if (staying && i == m_cursor)
                    return false;
                gone.must_append(i);
            }
        }
        JsonObject fields;
        fields.set("count"sv, static_cast<int>(m_order.size()));
        fields.set("cursor"sv, m_cursor);
        fields.set("gone"sv, AK::move(gone));
        fields.set("reverse"sv, reverse);
        fields.set("commit"sv, staying);
        fields.set("rows"sv, qBound(1, (m_view->height() - header - footer - 28) / row_height, 7));
        auto result = Epoch::answer("recent:step"sv, AK::move(fields));
        if (!result.has_value() || !result->is_object())
            return false;
        auto const& data = result->as_object();
        m_reverse = reverse;
        m_cursor = data.get_integer<int>("cursor"sv).value();
        m_position = data.get_integer<int>("position"sv).value();
        m_total = data.get_integer<int>("total"sv).value();
        m_rows.clear();
        for (auto const& slot : data.get_array("rows"sv)->values())
            m_rows.append(slot.as_integer<int>());
        if (m_cursor < 0 || m_cursor >= m_order.size() || !m_order[m_cursor])
            return false;
        if (!staying)
            m_idle.start();
        int w = qMin(452, qMax(1, m_view->width() - 24));
        int h = header + static_cast<int>(m_rows.size()) * row_height + footer;
        setGeometry((m_view->width() - w) / 2, (m_view->height() - h) / 2, w, h);
        setAccessibleName(m_window->is_private() == WebView::IsPrivate::Yes ? "Private tabs" : "Recent tabs");
        setAccessibleDescription(m_order[m_cursor]->url().includes_credentials() ? QStringLiteral("Web page") : m_order[m_cursor]->title().left(160));
        setProperty("epochCursor", m_cursor);
        setProperty("epochCount", m_total);
        update();
        return true;
    }

    void release()
    {
        // The source view receives its matching modifier-up event first.
        if (m_released || m_done)
            return;
        m_released = true;
        QTimer::singleShot(0, this, [this] { finish(true); });
    }

    void finish(bool commit)
    {
        if (m_done)
            return;
        QPointer<Tab> chosen;
        // Never silently switch to a different tab when the chosen one
        // closes or moves during the gesture.
        if (commit && select(m_reverse, true))
            chosen = m_order[m_cursor];
        m_done = true;
        if (active == this)
            active.clear();
        m_idle.stop();
        hide();
        if (m_attached && m_view)
            m_view->remove_floating_surface(*this);
        deleteLater();
        if (!chosen || !m_window || m_origin == chosen || m_window->current_tab() != m_origin)
            return;
        auto index = m_window->tab_index(chosen);
        if (index >= 0)
            m_window->activate_tab(index);
    }

private:
    void mousePressEvent(QMouseEvent* event) override
    {
        event->accept();
        auto y = event->position().toPoint().y() - header;
        if (event->button() != Qt::LeftButton || y < 0 || y / row_height >= m_rows.size())
            return finish(false);
        auto candidate = m_rows[y / row_height];
        if (!m_order[candidate] || m_order[candidate]->window() != m_window)
            return finish(false);
        m_cursor = candidate;
        finish(true);
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        auto const& colors = Theme::panel();
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(colors.surface);
        p.setPen(colors.edge);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 14, 14);
        auto ink = Theme::accent();
        auto text = [&](QRect rect, int pixels, QColor color, QString const& label, bool bold = false, bool right = false) {
            auto f = font();
            f.setPixelSize(pixels);
            f.setWeight(bold ? QFont::DemiBold : QFont::Normal);
            p.setFont(f);
            p.setPen(color);
            p.drawText(rect, (right ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter,
                p.fontMetrics().elidedText(label, Qt::ElideRight, qMax(0, rect.width())));
        };
        bool private_window = m_window && m_window->is_private() == WebView::IsPrivate::Yes;
        text({ 18, 0, width() - 94, header }, 14, colors.text, private_window ? "Private tabs" : "Recent tabs", true);
        text({ width() - 90, 0, 72, header }, 12, colors.muted, QString("%1 / %2").arg(m_position).arg(m_total), false, true);
        for (int row = 0; row < m_rows.size(); ++row) {
            int slot = m_rows[row];
            auto* tab = m_order[slot].data();
            if (!tab || tab->window() != m_window)
                continue;
            int y = header + row * row_height;
            bool selected = slot == m_cursor;
            if (selected) {
                p.setPen(Qt::NoPen);
                p.setBrush(colors.pressed);
                p.drawRoundedRect(QRect(8, y, width() - 16, row_height - 2), 9, 9);
                p.setBrush(ink);
                p.drawRoundedRect(QRect(8, y + 12, 3, 28), 1.5, 1.5);
            }
            auto url = tab->url();
            bool web = !url.includes_credentials() && url.scheme().is_one_of("http"sv, "https"sv);
            QString site = web ? QUrl(qstring_from_ak_string(url.serialize())).host() : url.scheme() == "about"sv ? "Browser page"
                                                                                                                  : "Local tab";
            auto title = url.includes_credentials() ? QStringLiteral("Web page") : tab->title().left(200).simplified();
            if (title.isEmpty())
                title = site;
            QStringList status { site };
            if (tab == m_origin)
                status << "Current";
            if (tab->is_pinned())
                status << "Pinned";
            if (!tab->is_loaded())
                status << "Sleeping";
            if (epoch_has_split(*tab))
                status << "Split";
            auto icon = tab->tab_icon();
            if (!tab->is_loaded()) {
                p.setPen(Qt::NoPen);
                p.setBrush(selected ? ink : colors.muted);
                QPainterPath moon;
                moon.addEllipse(QRectF(23, y + 18, 16, 16));
                QPainterPath shadow;
                shadow.addEllipse(QRectF(28, y + 14, 15, 15));
                p.drawPath(moon.subtracted(shadow));
            } else if (icon.isNull()) {
                p.setPen(QPen(selected ? ink : colors.muted, 1.3));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(QRectF(23, y + 18, 16, 16));
                p.drawEllipse(QRectF(27, y + 18, 8, 16));
                p.drawLine(23, y + 26, 39, y + 26);
            } else {
                icon.paint(&p, QRect(22, y + 17, 18, 18));
            }
            text({ 52, y + 7, width() - 122, 19 }, 14, colors.text, title, selected);
            text({ 52, y + 26, width() - 90, 18 }, 12, colors.muted, status.join("  ·  "));
            text({ width() - 75, y + 6, 53, 21 }, 11, selected ? ink : colors.muted, QString("#%1").arg(m_window->tab_index(tab) + 1), false, true);
        }
        text({ 18, height() - footer, width() - 36, footer }, 12, colors.muted, width() >= 335 ? "Release Control to switch  ·  Esc to cancel" : "Release Control to switch");
    }

    QPointer<BrowserWindow> m_window;
    QPointer<Tab> m_origin;
    QPointer<WebContentView> m_view;
    QList<QPointer<Tab>> m_order;
    QList<int> m_rows;
    QTimer m_idle;
    int m_cursor { 0 };
    int m_position { 0 };
    int m_total { 0 };
    bool m_reverse { false };
    bool m_attached { false };
    bool m_done { false };
    bool m_released { false };
};

}

void epoch_recent_tab_activated(Tab& tab)
{
    if (!active || active->owns(tab))
        return;
    if (auto* window = qobject_cast<BrowserWindow*>(tab.window()); window && active->belongs_to(*window))
        active->finish(false);
}

bool handle_epoch_recent_tabs(BrowserWindow& window, QWidget& widget, QEvent& event)
{
    switch (event.type()) {
    case QEvent::WindowDeactivate:
    case QEvent::Hide:
        if (active && active->on_surface(widget))
            active->finish(false);
        return false;
    case QEvent::MouseButtonPress:
        if (active && active->belongs_to(window) && &widget != active.data())
            active->finish(false);
        return false;
    case QEvent::ShortcutOverride:
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
        break;
    default:
        return false;
    }
    auto& key = static_cast<QKeyEvent&>(event);
    bool here = active && active->belongs_to(window);
    if (key.type() == QEvent::KeyRelease) {
        if (here && !key.isAutoRepeat() && key.key() == control_key)
            active->release();
        return false;
    }

    auto mods = key.modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::MetaModifier | Qt::AltModifier);
    bool cycle = (key.key() == Qt::Key_Tab || key.key() == Qt::Key_Backtab) && (mods == control || mods == (control | Qt::ShiftModifier));
    bool copy = key.key() == Qt::Key_C && mods == (Qt::ControlModifier | Qt::ShiftModifier);
    bool finish = here && (key.key() == Qt::Key_Escape || key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter);
    if (!cycle && !finish && !copy) {
        if (here && key.type() == QEvent::KeyPress && key.key() != control_key && key.key() != Qt::Key_Shift)
            active->finish(false);
        return false;
    }
    if (!window.current_tab() || !window.current_tab()->is_loaded() || QApplication::activeModalWidget() || QApplication::activePopupWidget())
        return false;
    if (cycle && (window.tab_count() > 2048 || epoch_presenting(window) || window.fullscreen_mode().is_api_fullscreen()))
        return false;

    event.accept();
    if (key.type() == QEvent::ShortcutOverride)
        return true;
    if (copy) {
        if (active)
            active->finish(false);
        if (!key.isAutoRepeat() && !epoch_presenting(window))
            handle_epoch_command(window.view(), "/copy link"sv);
        return true;
    }
    if (finish) {
        active->finish(key.key() != Qt::Key_Escape);
        return true;
    }
    if (active && !here)
        active->finish(false);
    if (window.tab_count() < 2)
        return true;
    bool reverse = key.key() == Qt::Key_Backtab || mods.testFlag(Qt::ShiftModifier);
    if (!active) {
        active = new Switcher(window);
        if (!active->begin(reverse))
            active->finish(false);
    } else if (!active->select(reverse, false)) {
        active->finish(false);
    }
    return true;
}

}
