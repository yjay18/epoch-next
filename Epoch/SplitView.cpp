/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/SessionLayout.h>
#include <Epoch/SplitView.h>
#include <Epoch/BrowserCards.h>
#include <Epoch/RecentTabs.h>
#include <Epoch/TabGroups.h>
#include <LibURL/Origin.h>
#include <LibURL/Parser.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QFocusEvent>
#include <QLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QStackedWidget>

namespace Ladybird {

namespace {

// The native Tab objects stay in Ladybird's own stack. This leaves their history,
// session IDs, popovers, audio controls and tab-bar order intact.
u64 key(Tab& tab)
{
    static u64 next;
    if (auto id = tab.property("epochSplitId").toULongLong())
        return id;
    auto id = ++next;
    tab.setProperty("epochSplitId", QVariant::fromValue<qulonglong>(id));
    return id;
}

String origin(Tab& tab)
{
    auto url = tab.url();
    if (url.includes_credentials() || !url.scheme().is_one_of("http"sv, "https"sv) || tab.is_in_report_review())
        return {};
    return url.origin().serialize();
}

class Grip final : public QWidget {
public:
    explicit Grip(QWidget* parent)
        : QWidget(parent)
    {
        setObjectName("epochSplitGrip");
        setCursor(Qt::SplitHCursor);
        setToolTip("Drag to resize. Double-click to center.");
        setAccessibleName("Resize split");
        setFocusPolicy(Qt::StrongFocus);
        hide();
    }

    Function<void(int)> moved;

private:
    virtual void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event->buttons().testFlag(Qt::LeftButton))
            moved(mapToParent(event->position().toPoint()).x() - width() / 2);
    }
    virtual void mouseDoubleClickEvent(QMouseEvent*) override { moved((parentWidget()->width() - width()) / 2); }
    virtual void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)
            moved(x() + (event->key() == Qt::Key_Right ? 24 : -24));
        else
            QWidget::keyPressEvent(event);
    }
    virtual void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().window());
        painter.setPen(Qt::NoPen);
        painter.setBrush(hasFocus() || underMouse() ? QColor(249, 112, 52) : palette().mid().color());
        painter.setRenderHint(QPainter::Antialiasing);
        painter.drawRoundedRect(QRect((width() - 3) / 2, (height() - 34) / 2, 3, 34), 1.5, 1.5);
    }
};

class SplitView final : public QObject {
public:
    SplitView(BrowserWindow& window, QStackedWidget& stack)
        : QObject(&stack)
        , m_window(&window)
        , m_stack(stack)
    {
        stack.setProperty("epochSplitController", QVariant::fromValue<QObject*>(this));
        connect(&window.fullscreen_mode(), &FullscreenMode::on_exit_fullscreen, this, [this] { refresh(); });
    }

    static SplitView* find(Tab& tab, bool create = false)
    {
        auto* stack = qobject_cast<QStackedWidget*>(tab.parentWidget());
        auto* window = qobject_cast<BrowserWindow*>(tab.window());
        if (!stack || !window || stack->indexOf(&tab) < 0)
            return nullptr;
        if (auto* controller = stack->property("epochSplitController").value<QObject*>())
            return static_cast<SplitView*>(controller);
        return create ? new SplitView(*window, *stack) : nullptr;
    }

    JsonObject plan(Tab& source, StringView op, Tab* other = nullptr)
    {
        JsonArray tabs;
        m_tabs.clear();
        for (int i = 0; i < m_stack.count(); ++i) {
            auto* tab = qobject_cast<Tab*>(m_stack.widget(i));
            if (!tab)
                continue;
            auto id = key(*tab);
            m_tabs.insert(id, tab);
            JsonObject info;
            info.set("id"sv, id);
            auto address = origin(*tab);
            if (address.is_empty() && m_starting.contains(id) && tab->url().serialize() == "about:blank"sv)
                address = m_starting.value(id);
            else
                m_starting.remove(id);
            info.set("origin"sv, move(address));
            info.set("recent"sv, static_cast<u64>(tab->property("epochVisited").toULongLong()));
            tabs.must_append(move(info));
        }
        JsonObject request;
        request.set("tabs"sv, move(tabs));
        request.set("active"sv, key(source));
        request.set("op"sv, MUST(String::from_utf8(op)));
        if (other)
            request.set("other"sv, key(*other));
        request.set("pairs"sv, m_pairs);
        auto answer = Epoch::answer("split:plan"sv, move(request));
        if (answer.has_value() && answer->is_object())
            return answer->as_object();
        return {};
    }

    Tab* lookup(u64 id) const
    {
        auto* tab = m_tabs.value(id).data();
        return tab && m_stack.indexOf(tab) >= 0 ? tab : nullptr;
    }

    QString act(Tab& source, StringView operation, Tab* other = nullptr)
    {
        auto result = plan(source, operation, other);
        if (!result.get_bool("ok"sv).value_or(false))
            return qstring_from_ak_string(result.get_string("message"sv).value_or("Split view is unavailable"_string));
        auto* target = lookup(result.get_integer<u64>("focus"sv).value());
        if (!target)
            return "The other tab has closed";
        m_pairs = result.get_array("pairs"sv).release_value();
        epoch_layout_changed(*m_window);
        if (operation != "leave"sv && target != m_window->current_tab())
            m_window->activate_tab(m_stack.indexOf(target));
        refresh();
        return {};
    }

    void refresh()
    {
        if (!m_window || m_updating)
            return;
        QScopedValueRollback guard(m_updating, true);
        auto* active = m_window->current_tab();
        if (!active || m_stack.indexOf(active) < 0 || !has(*active)) {
            clear_panes();
            if (!m_pairs.size()) {
                m_tabs.clear();
                m_starting.clear();
            }
            return;
        }
        auto result = plan(*active, "sync"sv);
        auto count = m_pairs.size();
        m_pairs = result.get_array("pairs"sv).value_or(JsonArray {});
        if (count != m_pairs.size())
            epoch_layout_changed(*m_window);
        auto pair = result.get_object("pair"sv);
        if (!pair.has_value()) {
            clear_panes();
            return;
        }
        auto* left = lookup(pair->get_integer<u64>("left"sv).value());
        auto* right = lookup(pair->get_integer<u64>("right"sv).value());
        if (!left || !right) {
            clear_panes();
            return;
        }
        if (left != m_left || right != m_right) {
            clear_panes();
            m_left = left;
            m_right = right;
            m_left_listener = connect(left, &Tab::url_changed, this, [this] { refresh(); });
            m_right_listener = connect(right, &Tab::url_changed, this, [this] { refresh(); });
            qApp->installEventFilter(this);
        }
        m_ratio = pair->get_u32("ratio"sv).value();
        arrange();
    }

    bool has(Tab& tab) const
    {
        if (!m_pairs.size())
            return false;
        for (auto const& value : m_pairs.values()) {
            auto const& pair = value.as_object();
            if (pair.get_integer<u64>("left"sv) == key(tab) || pair.get_integer<u64>("right"sv) == key(tab))
                return true;
        }
        return false;
    }

    JsonArray slots_for_save() const
    {
        JsonArray result;
        for (auto const& value : m_pairs.values()) {
            auto pair = value.as_object();
            auto* left = lookup(pair.get_u64("left"sv).value());
            auto* right = lookup(pair.get_u64("right"sv).value());
            if (!left || !right)
                continue;
            pair.set("left"sv, m_stack.indexOf(left));
            pair.set("right"sv, m_stack.indexOf(right));
            result.must_append(move(pair));
        }
        return result;
    }

    void restore(JsonArray const& pairs, JsonArray const& tabs)
    {
        auto count = static_cast<size_t>(m_stack.count());
        if (tabs.size() != count)
            return;
        for (auto const& value : pairs.values()) {
            if (!value.is_object())
                continue;
            auto pair = value.as_object();
            auto left = pair.get_u64("left"sv).value_or(count);
            auto right = pair.get_u64("right"sv).value_or(count);
            if (left >= count || right >= count)
                continue;
            for (auto index : { left, right }) {
                auto* tab = m_window->tab_at(static_cast<int>(index));
                auto id = key(*tab);
                pair.set(index == left ? "left"sv : "right"sv, id);
                if (auto url = URL::Parser::basic_parse(tabs[index].as_object().get_string("url"sv).value()); url.has_value())
                    m_starting.insert(id, url->origin().serialize());
            }
            m_pairs.must_append(move(pair));
        }
        refresh();
        epoch_layout_changed(*m_window);
    }

private:
    QPushButton* header(bool is_left)
    {
        auto* button = new QPushButton(&m_stack);
        button->setObjectName(is_left ? "epochSplitLeft" : "epochSplitRight");
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        button->setStyleSheet("QPushButton { background: palette(window); color: palette(window-text); font-size: 12px;"
                              " border: none; border-bottom: 2px solid transparent; text-align: left; padding-left: 12px; }"
                              "QPushButton:hover { background: palette(midlight); }"
                              "QPushButton:checked { border-bottom-color: #fa6b2b; font-weight: 600; }");
        connect(button, &QPushButton::clicked, this, [this, is_left] {
            auto* tab = (is_left ? m_left : m_right).data();
            if (tab && m_window) {
                focus(*tab);
                refresh();
            }
        });
        return button;
    }

    void focus(Tab& target)
    {
        if (!m_window || &target == m_window->current_tab() || m_stack.indexOf(&target) < 0)
            return;
        m_window->activate_tab(m_stack.indexOf(&target));
    }

    void release_layout()
    {
        if (!m_arranged)
            return;
        m_arranged = false;
        for (auto* pane : { m_left.data(), m_right.data() }) {
            if (pane && pane != m_window->current_tab() && m_stack.indexOf(pane) >= 0) {
                pane->hide();
                if (pane->is_loaded())
                    pane->view().set_system_visibility_state(Web::HTML::VisibilityState::Hidden);
            }
        }
        m_left_header->hide();
        m_right_header->hide();
        m_grip->hide();
        m_stack.layout()->setEnabled(true);
        m_stack.layout()->invalidate();
        m_stack.layout()->activate();
        if (auto* current = m_stack.currentWidget())
            current->setGeometry(m_stack.contentsRect());
    }

    void clear_panes()
    {
        if (!m_left && !m_right && !m_arranged)
            return;
        qApp->removeEventFilter(this);
        disconnect(m_left_listener);
        disconnect(m_right_listener);
        release_layout();
        m_left = nullptr;
        m_right = nullptr;
    }

    void arrange(Optional<int> cursor = {})
    {
        if (!m_left || !m_right || !m_window)
            return;
        auto area = m_stack.contentsRect();
        JsonObject geometry;
        geometry.set("width"sv, area.width());
        geometry.set("ratio"sv, m_ratio);
        if (cursor.has_value())
            geometry.set("x"sv, *cursor);
        auto response = Epoch::answer("split:layout"sv, move(geometry));
        if (!response.has_value() || !response->is_object() || !response->as_object().get_bool("show"sv).value_or(false)
            || m_window->fullscreen_mode().is_api_fullscreen() || epoch_presenting(*m_window) || area.height() < 130) {
            release_layout();
            return;
        }
        auto const& layout = response->as_object();
        if (cursor.has_value()) {
            m_ratio = layout.get_u32("ratio"sv).value();
            for (size_t i = 0; i < m_pairs.size(); ++i) {
                if (m_pairs[i].as_object().get_integer<u64>("left"sv) == key(*m_left)) {
                    auto updated = m_pairs[i].as_object();
                    updated.set("ratio"sv, m_ratio);
                    m_pairs.set(i, move(updated));
                    epoch_layout_changed(*m_window);
                    break;
                }
            }
        }
        if (!m_grip) {
            m_grip = new Grip(&m_stack);
            m_grip->moved = [this](int x) { arrange(x); };
            m_left_header = header(true);
            m_right_header = header(false);
        }
        int width = layout.get_integer<int>("left"sv).value();
        int handle = layout.get_integer<int>("handle"sv).value();
        m_arranged = true;
        m_stack.layout()->setEnabled(false);
        auto display = [&](Tab& tab, QPushButton& button, int x, int w) {
            constexpr int header_height = 30;
            tab.setGeometry(area.x() + x, area.y() + header_height, w, area.height() - header_height);
            if (!tab.is_loaded()) {
                m_starting.insert(key(tab), origin(tab));
                tab.ensure_loaded();
            }
            tab.show();
            if (m_stack.isVisible())
                tab.view().set_system_visibility_state(Web::HTML::VisibilityState::Visible);
            tab.update_permission_prompts();
            button.setGeometry(area.x() + x, area.y(), w, header_height);
            auto text = qstring_from_ak_string(origin(tab));
            if (text.isEmpty())
                text = QStringLiteral("Loading…");
            button.setToolTip(text);
            button.setText(button.fontMetrics().elidedText(text, Qt::ElideMiddle, w - 24).replace("&", "&&"));
            button.setChecked(&tab == m_window->current_tab());
            button.show();
            button.raise();
        };
        display(*m_left, *m_left_header, 0, width);
        display(*m_right, *m_right_header, width + handle, layout.get_integer<int>("right"sv).value());
        m_grip->setGeometry(area.x() + width, area.y(), handle, area.height());
        m_grip->show();
        m_grip->raise();
    }

    virtual bool eventFilter(QObject* object, QEvent* event) override
    {
        if (!m_window || m_updating || !m_left || !m_right)
            return false;
        if (object == &m_stack && (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            QScopedValueRollback guard(m_updating, true);
            arrange();
        }
        if (!m_arranged || (event->type() != QEvent::FocusIn && event->type() != QEvent::MouseButtonPress))
            return false;
        // Qt can give the other pane transient focus as it hides the old
        // page. During currentChanged the strip already names the new tab
        // while BrowserWindow still points at the outgoing split. Selecting
        // a pane here would overwrite the new selection reentrantly.
        if (m_window->tab_widget().current_index() != m_stack.indexOf(m_window->current_tab()))
            return false;
        auto* widget = qobject_cast<QWidget*>(object);
        if (!widget)
            return false;
        auto* tab = (m_window->current_tab() == m_left ? m_right : m_left).data();
        if (tab && (tab == widget || tab->isAncestorOf(widget)))
            focus(*tab);
        return false;
    }

    QPointer<BrowserWindow> m_window;
    QStackedWidget& m_stack;
    JsonArray m_pairs;
    QHash<u64, QPointer<Tab>> m_tabs;
    QHash<u64, String> m_starting;
    QPointer<Tab> m_left;
    QPointer<Tab> m_right;
    QMetaObject::Connection m_left_listener;
    QMetaObject::Connection m_right_listener;
    QPushButton* m_left_header { nullptr };
    QPushButton* m_right_header { nullptr };
    Grip* m_grip { nullptr };
    u32 m_ratio { 500 };
    bool m_updating { false };
    bool m_arranged { false };
};

}

bool epoch_has_split(Tab& tab)
{
    auto* controller = SplitView::find(tab);
    return controller && controller->has(tab);
}

void refresh_epoch_split(Tab& tab)
{
    if (auto* controller = SplitView::find(tab))
        controller->refresh();
}

JsonArray epoch_split_slots(BrowserWindow& window)
{
    if (window.current_tab()) {
        if (auto* controller = SplitView::find(*window.current_tab()))
            return controller->slots_for_save();
    }
    return {};
}

void restore_epoch_splits(BrowserWindow& window, JsonArray const& splits, JsonArray const& tabs)
{
    if (window.current_tab() && splits.size()) {
        if (auto* controller = SplitView::find(*window.current_tab(), true))
            controller->restore(splits, tabs);
    }
}

void epoch_tab_activated(Tab& tab)
{
    epoch_recent_tab_activated(tab);
    static u64 sequence;
    tab.setProperty("epochVisited", QVariant::fromValue<qulonglong>(++sequence));
    tab.update_permission_prompts();
    refresh_epoch_split(tab);
}

void epoch_tab_leaving(Tab& tab)
{
    BrowserCards::tabs_changed(tab);
    if (auto* controller = SplitView::find(tab); controller && controller->has(tab))
        (void)controller->act(tab, "leave"sv);
}

QString epoch_split_action(Tab& tab, StringView operation, Tab* other)
{
    auto* controller = SplitView::find(tab, true);
    if (!controller || (other && other->parentWidget() != tab.parentWidget()))
        return "Choose tabs from this window";
    auto result = controller->act(tab, operation, other);
    if (auto* window = qobject_cast<BrowserWindow*>(tab.window()))
        epoch_groups_changed(*window->tab_widget().tab_bar());
    return result;
}

void add_epoch_split_menu(QMenu& menu, Tab& source)
{
    auto* split = menu.addMenu("Split with");
    auto* swap = menu.addAction("Swap sides");
    auto* leave = menu.addAction("Leave split");
    QObject::connect(swap, &QAction::triggered, &source, [&source] { epoch_split_action(source, "swap"sv); });
    QObject::connect(leave, &QAction::triggered, &source, [&source] { epoch_split_action(source, "leave"sv); });
    QObject::connect(&menu, &QMenu::aboutToShow, &source, [split, swap, leave, &source] {
        auto* controller = SplitView::find(source, true);
        auto state = controller ? controller->plan(source, "menu"sv) : JsonObject {};
        split->clear();
        split->menuAction()->setVisible(state.get_bool("eligible"sv).value_or(false));
        swap->setVisible(state.get_object("pair"sv).has_value());
        leave->setVisible(swap->isVisible());
        if (auto choices = state.get_array("choices"sv); choices.has_value()) {
            for (auto const& id : choices->values()) {
                auto* tab = controller->lookup(id.get_u64().value());
                if (!tab)
                    continue;
                auto label = tab->title().simplified();
                if (label.isEmpty())
                    label = qstring_from_ak_string(origin(*tab));
                if (label.size() > 60)
                    label = label.left(59) + QStringLiteral("…");
                auto* action = split->addAction(label.replace("&", "&&"));
                action->setToolTip(qstring_from_ak_string(origin(*tab)));
                QObject::connect(action, &QAction::triggered, &source, [&source, target = QPointer<Tab>(tab)] {
                    if (target)
                        epoch_split_action(source, "join"sv, target);
                });
            }
        }
        split->setEnabled(!split->isEmpty());
    });
}

}
