/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/FrameTheme.h>
#include <Epoch/Presentation.h>
#include <Epoch/Selection/Plan.h>
#include <Epoch/Selection/Tabs.h>
#include <QApplication>
#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>

namespace Ladybird {

void paint_epoch_selection(QPainter& painter, QRectF const& shape, bool vertical)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    auto ink = Theme::accent_fill();
    auto wash = ink;
    wash.setAlpha(39);
    painter.setBrush(wash);
    painter.setPen(QPen(ink, 1.6));
    auto bounds = vertical ? shape.adjusted(1.5, 1.5, -1.5, -1.5) : shape.adjusted(1, .5, -1, -.5);
    painter.drawRoundedRect(bounds, 7, 7);
    painter.restore();
}

class EpochSelection final : public QObject {
    // Listen for Escape in this window only while there is a selection.
    // The global filter never sees ordinary pointer motion while idle.
    class Escape final : public QObject {
    public:
        explicit Escape(EpochSelection& owner)
            : m_owner(owner)
        {
        }

        bool eventFilter(QObject* object, QEvent* e) override
        {
            if (e->type() != QEvent::KeyPress && e->type() != QEvent::ShortcutOverride)
                return false;
            auto* target = qobject_cast<QWidget*>(object);
            if (!target || target->window() != m_owner.m_bar.window() || static_cast<QKeyEvent*>(e)->key() != Qt::Key_Escape)
                return false;
            if (e->type() == QEvent::KeyPress)
                m_owner.clear();
            e->accept();
            return true;
        }

    private:
        EpochSelection& m_owner;
    };

public:
    explicit EpochSelection(TabBar& bar)
        : QObject(&bar)
        , m_bar(bar)
        , m_escape(*this)
    {
        m_bar.installEventFilter(this);
        connect(&bar, &QTabBar::currentChanged, this, [this] {
            if (m_picked.isEmpty())
                return;
            QTimer::singleShot(0, this, [this] {
                auto* host = window();
                if (!host || !m_anchor || host->current_tab() != m_anchor)
                    clear();
            });
        });
    }

private:
    BrowserWindow* window() const { return qobject_cast<BrowserWindow*>(m_bar.window()); }

    void clear()
    {
        m_press = nullptr;
        m_consumed = false;
        m_drag.reset();
        if (m_badge)
            m_badge->hide();
        if (m_marker) {
            m_marker->hide();
            m_marker->deleteLater();
            m_marker = nullptr;
        }
        if (m_picked.isEmpty())
            return;
        qApp->removeEventFilter(&m_escape);
        for (auto& connection : m_connections)
            QObject::disconnect(connection);
        m_connections.clear();
        for (auto const& tab : m_picked)
            if (tab)
                tab->setProperty("epochPicked", {});
        m_anchor = nullptr;
        m_picked.clear();
        m_bar.update();
    }

    void pick(BrowserWindow& host, int slot, bool range)
    {
        if (!m_picked.isEmpty() && host.current_tab() != m_anchor)
            clear();
        auto request = Selection::request(host, m_picked, false);
        request.set("slot"sv, slot);
        request.set("range"sv, range);
        auto result = Selection::decide("split:pick"sv, AK::move(request));
        auto picked = result.get_array("picked"sv);
        clear();
        if (!picked.has_value() || picked->size() < 2)
            return;
        m_anchor = host.current_tab();
        for (auto const& value : picked->values()) {
            auto* tab = host.tab_at(value.as_integer<int>());
            m_picked.append(tab);
            tab->setProperty("epochPicked", true);
            m_connections.append(connect(tab, &QObject::destroyed, this, [this] { clear(); }));
        }
        m_bar.update();
        qApp->installEventFilter(&m_escape);
    }

    struct Landing {
        QPointer<BrowserWindow> target;
        int edge { -1 };
        bool empty { false };
    };

    Landing landing(QPoint global) const
    {
        // This is a local strip drag, with no external drag payload.
        auto* top = m_bar.rect().contains(m_bar.mapFromGlobal(global)) ? m_bar.window() : QApplication::topLevelAt(global);
        if (!top)
            return { {}, -1, true };
        auto* host = qobject_cast<BrowserWindow*>(top);
        if (!host || !host->can_change_tab_set() || !host->current_tab() || epoch_presenting(*host))
            return {};
        auto* source = window();
        if (!source || (host != source && (host->is_private() == WebView::IsPrivate::Yes || source->is_private() == WebView::IsPrivate::Yes)))
            return {};
        auto* bar = host->tab_widget().tab_bar();
        auto p = bar->mapFromGlobal(global);
        if (!bar->isVisible() || !bar->rect().adjusted(-6, -8, 6, 8).contains(p))
            return {};
        int slot = bar->tab_index_at(p);
        if (slot < 0)
            return { host, bar->count() };
        auto rect = bar->visual_tab_rect(slot);
        bool after = bar->tab_layout() == TabLayout::Horizontal ? p.x() > rect.center().x() : p.y() > rect.center().y();
        return { host, slot + (after ? 1 : 0) };
    }

    void preview(QPoint global)
    {
        auto drop = landing(global);
        bool can_detach = m_drag->plan.get_integer<int>("afterMove"sv).has_value();
        bool valid = drop.target == window() || (can_detach && (drop.target || drop.empty));
        if (!m_badge) {
            m_badge = new QLabel(&m_bar);
            m_badge->setObjectName("epochDragTabs");
            m_badge->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_badge->setAlignment(Qt::AlignCenter);
        }
        auto tone = valid ? Theme::accent_fill() : QColor("#53565d");
        m_badge->setStyleSheet(QString("QLabel {border-radius:8px; padding:4px 10px; font-size:12px; font-weight:600; color:white; background:%1;}").arg(tone.name()));
        m_badge->setText(valid ? QStringLiteral("%1 tabs").arg(m_picked.size()) : QStringLiteral("Cancel"));
        m_badge->adjustSize();
        auto at = m_bar.mapFromGlobal(global);
        auto x = qBound(0, at.x() - m_badge->width() / 2, qMax(0, m_bar.width() - m_badge->width()));
        auto y = qBound(0, at.y() - m_badge->height() / 2, qMax(0, m_bar.height() - m_badge->height()));
        m_badge->move(x, y);
        m_badge->show();
        m_badge->raise();
        if (m_marker)
            m_marker->hide();
        if (!valid || !drop.target || drop.edge < 0)
            return;
        auto* target = drop.target->tab_widget().tab_bar();
        if (!m_marker || m_marker->parentWidget() != target) {
            if (m_marker)
                m_marker->deleteLater();
            m_marker = new QWidget(target);
            m_marker->setAttribute(Qt::WA_TransparentForMouseEvents);
            m_marker->setStyleSheet("background:" + Theme::accent_fill().name() + ";border-radius:1px");
        }
        int first = drop.edge;
        while (first < target->count() && !target->isTabVisible(first))
            ++first;
        auto before = first < target->count();
        if (!before) {
            --first;
            while (first >= 0 && !target->isTabVisible(first))
                --first;
        }
        if (first < 0)
            return;
        auto rect = target->visual_tab_rect(first);
        if (target->tab_layout() == TabLayout::Horizontal)
            m_marker->setGeometry((before ? rect.left() : rect.right()) - 1, rect.top() + 2, 3, rect.height() - 4);
        else
            m_marker->setGeometry(rect.left() + 2, (before ? rect.top() : rect.bottom()) - 1, rect.width() - 4, 3);
        m_marker->show();
        m_marker->raise();
    }

    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Hide && !m_picked.isEmpty())
            clear();
        if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::ContextMenu
            && !(event->type() == QEvent::MouseMove && m_press) && !(event->type() == QEvent::MouseButtonRelease && (m_press || m_consumed)))
            return false;
        auto* host = window();
        if (!host || !host->current_tab() || !host->can_change_tab_set() || epoch_presenting(*host)) {
            clear();
            return false;
        }
        if (event->type() == QEvent::ContextMenu) {
            auto* context = static_cast<QContextMenuEvent*>(event);
            int index = m_bar.tab_index_at(context->pos());
            if (index < 0 || !m_picked.contains(host->tab_at(index))) {
                clear();
                return false;
            }
            auto snapshot = Selection::Snapshot::create(*host, m_picked);
            clear();
            m_bar.m_pressed_tab = nullptr;
            if (snapshot) {
                auto* menu = Selection::menu(snapshot);
                connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
                menu->popup(context->globalPos());
            }
            context->accept();
            return true;
        }
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->type() == QEvent::MouseButtonPress) {
            if (mouse->button() != Qt::LeftButton)
                return false;
            auto slot = m_bar.tab_index_at(mouse->pos());
            if (slot >= 0 && mouse->modifiers().testAnyFlags(Qt::ControlModifier | Qt::ShiftModifier)) {
                pick(*host, slot, mouse->modifiers().testFlag(Qt::ShiftModifier));
                m_consumed = true;
            } else if (slot >= 0 && m_picked.contains(host->tab_at(slot))) {
                m_press = host->tab_at(slot);
                m_start = mouse->pos();
            } else {
                clear();
                return false;
            }
            m_bar.m_pressed_tab = nullptr;
        } else if (mouse->type() == QEvent::MouseMove) {
            if (!mouse->buttons().testFlag(Qt::LeftButton)) {
                clear();
                return false;
            }
            if (!m_drag && (m_start - mouse->pos()).manhattanLength() >= QApplication::startDragDistance())
                m_drag = Selection::Snapshot::create(*host, m_picked);
            if (m_drag)
                preview(mouse->globalPosition().toPoint());
        } else if (mouse->button() == Qt::LeftButton) {
            if (m_consumed) {
                m_consumed = false;
            } else {
                auto press = m_press;
                auto drag = m_drag;
                auto drop = landing(mouse->globalPosition().toPoint());
                clear();
                if (press && !drag && host->tab_index(press) >= 0)
                    host->activate_tab(host->tab_index(press));
                else if (drag && press && drop.target == host)
                    drag->reorder(*press, drop.edge);
                else if (drag && (drop.target || drop.empty) && drag->plan.get_integer<int>("afterMove"sv).has_value())
                    drag->transfer(drop.target, drop.target ? Optional<int>(drop.edge) : OptionalNone {});
            }
        }
        mouse->accept();
        return true;
    }

    TabBar& m_bar;
    Escape m_escape;
    Selection::Tabs m_picked;
    QList<QMetaObject::Connection> m_connections;
    QPointer<Tab> m_anchor;
    QPointer<Tab> m_press;
    QPoint m_start;
    std::shared_ptr<Selection::Snapshot> m_drag;
    QPointer<QLabel> m_badge;
    QPointer<QWidget> m_marker;
    bool m_consumed { false };
};

void install_epoch_selection(TabBar& bar)
{
    new EpochSelection(bar);
}

}
