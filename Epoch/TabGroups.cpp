/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/SplitView.h>
#include <Epoch/SessionLayout.h>
#include <Epoch/TabGroups.h>
#include <LibURL/Origin.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>

#include <QInputDialog>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QTimer>

namespace Ladybird {

namespace {

struct Color {
    QRgb rgb;
    char const* name;
};
constexpr Color colors[] {
    { 0xff6a2b, "Orange" }, { 0x5aa9e6, "Blue" }, { 0x7bc47f, "Green" }, { 0xc792ea, "Purple" },
    { 0xe6c35a, "Yellow" }, { 0xe06c75, "Red" }, { 0xecebe6, "Grey" }
};

struct Set {
    String name;
    int color;
    bool folded;
    QList<QPointer<Tab>> members;
};

QIcon swatch(int index)
{
    QPixmap icon(16, 16);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor::fromRgb(colors[index].rgb));
    painter.setPen(QColor(0, 0, 0, 30));
    painter.drawEllipse(2, 2, 12, 12);
    return QIcon(icon);
}

void clear_badge(Tab& tab)
{
    if (!tab.property("epochGrouped").toBool())
        return;
    for (auto key : { "epochGrouped", "epochGroupColor", "epochGroupLabel", "epochGroupFolded", "epochBadgeEnd" })
        tab.setProperty(key, QVariant {});
}

// No controller or additional widget for a window without groups. A Tab
// pointer, never a transient strip position, keeps membership across moves.
class Groups final : public QObject {
public:
    Groups(BrowserWindow& window, TabBar& bar)
        : QObject(&bar)
        , m_window(window)
        , m_bar(bar)
    {
        m_bar.setProperty("epochGroups", QVariant::fromValue<QObject*>(this));
        connect(&bar, &QTabBar::tabMoved, this, [this] { queue(); });
        connect(&bar, &QTabBar::currentChanged, this, [this](int i) {
            if (!m_applying && i >= 0 && !m_bar.isTabVisible(i))
                reveal(i);
        });
    }

    static Groups* get(TabBar& bar)
    {
        return static_cast<Groups*>(bar.property("epochGroups").value<QObject*>());
    }
    static Groups* get(BrowserWindow& window, bool create = false)
    {
        auto& bar = *window.tab_widget().tab_bar();
        auto* groups = get(bar);
        if (!groups && create && window.is_private() == WebView::IsPrivate::No)
            groups = new Groups(window, bar);
        return groups;
    }

    int group_of(Tab& tab) const
    {
        for (int i = 0; i < m_groups.size(); ++i) {
            if (m_groups[i].members.contains(&tab))
                return i;
        }
        return -1;
    }
    QList<Set> const& groups() const { return m_groups; }

    JsonArray slots_for_save(bool preserve_indices = false) const
    {
        JsonArray groups;
        QHash<Tab*, int> indices;
        for (int i = 0; i < m_window.tab_count(); ++i)
            indices.insert(m_window.tab_at(i), i);
        for (auto const& group : m_groups) {
            JsonObject info;
            info.set("name"sv, group.name);
            info.set("color"sv, group.color);
            info.set("folded"sv, group.folded);
            JsonArray members;
            for (auto const& tab : group.members) {
                if (auto i = indices.value(tab.data(), -1); i >= 0)
                    members.must_append(i);
            }
            // A whole group can close between two paints. Do not retain an
            // empty label in a layout taken before the queued strip refresh.
            if (!preserve_indices && members.is_empty())
                continue;
            info.set("slots"sv, move(members));
            groups.must_append(move(info));
        }
        return groups;
    }

    void queue()
    {
        if (m_queued || m_applying || m_groups.isEmpty())
            return;
        m_queued = true;
        QTimer::singleShot(0, this, [this] {
            m_queued = false;
            if (m_window.current_tab() && !m_groups.isEmpty())
                (void)act("refresh"sv);
        });
    }

    void replace(Tab& old_tab, Tab* next)
    {
        if (auto i = group_of(old_tab); i >= 0) {
            auto& members = m_groups[i].members;
            if (next)
                members[members.indexOf(&old_tab)] = next;
            else
                members.removeAll(&old_tab);
            clear_badge(old_tab);
            queue();
        }
    }

    void reveal(int index)
    {
        if (m_applying || index < 0 || index >= m_window.tab_count() || m_bar.isTabVisible(index))
            return;
        auto* tab = m_window.tab_at(index);
        auto group = tab ? group_of(*tab) : -1;
        if (group < 0)
            return m_bar.setTabVisible(index, true);
        if (m_groups[group].folded) {
            JsonObject data;
            data.set("group"sv, group);
            (void)act("fold"sv, move(data));
        }
    }

    QString act(StringView action, JsonObject request = {})
    {
        if (m_applying || m_bar.count() != m_window.tab_count() || !m_window.current_tab())
            return "The tabs changed. Try again.";
        QScopedValueRollback guard(m_applying, true);
        JsonArray tabs;
        QList<QPointer<Tab>> original;
        for (int i = 0; i < m_window.tab_count(); ++i) {
            auto* tab = m_window.tab_at(i);
            if (!tab)
                return "The tabs changed. Try again.";
            original.append(tab);
            JsonObject entry;
            entry.set("pinned"sv, tab->is_pinned());
            if (action == "sites"sv) {
                auto const& url = tab->url();
                if (url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials())
                    entry.set("origin"sv, url.origin().serialize());
            }
            tabs.must_append(move(entry));
        }
        if (!request.has("groups"sv))
            request.set("groups"sv, slots_for_save(true));
        request.set("tabs"sv, move(tabs));
        request.set("splits"sv, epoch_split_slots(m_window));
        auto method = MUST(String::formatted("groups:{}", action));
        auto answer = Epoch::answer(method, move(request));
        if (!answer.has_value() || !answer->is_object())
            return "Groups are unavailable";
        auto const& result = answer->as_object();
        if (!result.get_bool("ok"sv).value_or(false))
            return qstring_from_ak_string(result.get_string("message"sv).value_or("Couldn’t update groups"_string));
        auto order = result.get_array("order"sv);
        auto sets = result.get_array("groups"sv);
        if (!order.has_value() || order->size() != static_cast<size_t>(original.size()) || !sets.has_value())
            return "The tabs changed. Try again.";
        QList<Set> next;
        for (auto const& value : sets->values()) {
            auto const& set = value.as_object();
            auto color = set.get_integer<int>("color"sv).value_or(-1);
            if (color < 0 || color >= static_cast<int>(sizeof(colors) / sizeof(*colors)))
                return "Invalid group color";
            Set group { set.get_string("name"sv).value(), color, set.get_bool("folded"sv).value_or(false), {} };
            auto members = set.get_array("slots"sv);
            if (!members.has_value())
                return "Missing group members";
            for (auto const& entry : members->values()) {
                auto* tab = original.value(entry.as_integer<int>()).data();
                if (!tab)
                    return "The tabs changed. Try again.";
                group.members.append(tab);
            }
            next.append(move(group));
        }
        QSet<int> seen;
        for (auto const& item : order->values()) {
            auto index = item.as_integer<int>();
            if (seen.contains(index) || !original.value(index))
                return "The tabs changed. Try again.";
            seen.insert(index);
        }
        m_groups = move(next);
        int target = 0;
        for (auto const& item : order->values()) {
            auto* tab = original.at(item.as_integer<int>()).data();
            if (tab && m_window.tab_at(target) != tab)
                m_window.move_tab(m_window.tab_index(tab), target);
            ++target;
        }
        update_strip();
        epoch_layout_changed(m_window);
        if (action == "sites"sv && result.get_integer<int>("created"sv) == 0)
            return "No ungrouped sites with two or more tabs";
        return {};
    }

private:
    void update_strip()
    {
        QHash<Tab*, int> membership;
        for (int i = 0; i < m_groups.size(); ++i) {
            for (auto const& tab : m_groups[i].members)
                membership.insert(tab.data(), i);
        }
        QSet<int> led;
        auto* active = m_window.current_tab();
        auto selected = membership.value(active, -1);
        for (int i = 0; i < m_window.tab_count(); ++i) {
            auto* tab = m_window.tab_at(i);
            auto group_index = membership.value(tab, -1);
            if (group_index < 0) {
                clear_badge(*tab);
                if (!m_bar.isTabVisible(i))
                    m_bar.setTabVisible(i, true);
                continue;
            }
            auto const& group = m_groups[group_index];
            bool folded = group.folded && group.members.size() > 1;
            bool leader = folded && selected == group_index ? tab == active : !led.contains(group_index);
            if (leader)
                led.insert(group_index);
            auto label = qstring_from_ak_string(group.name);
            if (folded)
                label += QString(" · %1").arg(group.members.size());
            tab->setProperty("epochGrouped", true);
            tab->setProperty("epochGroupColor", QColor::fromRgb(colors[group.color].rgb));
            tab->setProperty("epochGroupLabel", leader ? label : QString {});
            tab->setProperty("epochGroupFolded", folded);
            tab->setProperty("epochBadgeEnd", 0);
            // A group must never conceal a new camera, microphone or playback indicator.
            bool busy = tab->is_loaded() && (tab->view().tab_indicator_visible(WebView::TabIndicator::PlayingAudio) || tab->view().tab_indicator_visible(WebView::TabIndicator::UsingCamera) || tab->view().tab_indicator_visible(WebView::TabIndicator::UsingMicrophone));
            bool visible = !folded || leader || busy;
            if (visible != m_bar.isTabVisible(i))
                m_bar.setTabVisible(i, visible);
        }
        m_bar.refresh_group_rows();
    }

    BrowserWindow& m_window;
    TabBar& m_bar;
    QList<Set> m_groups;
    bool m_applying { false };
    bool m_queued { false };
};

// Menu entries retain an actual group member while a menu is open. If a
// group disappears, its old index cannot accidentally name another group.
void apply_to(Tab& source, StringView action, Tab* anchor = nullptr, JsonObject request = {})
{
    auto* window = qobject_cast<BrowserWindow*>(source.window());
    if (!window || window->tab_index(&source) < 0 || !window->current_tab())
        return;
    if (anchor) {
        auto* groups = Groups::get(*window);
        auto index = groups ? groups->group_of(*anchor) : -1;
        if (index < 0)
            return;
        request.set("group"sv, index);
    }
    if (action.is_one_of("new"sv, "add"sv, "remove"sv)) {
        JsonArray selection;
        selection.must_append(window->tab_index(&source));
        request.set("selected"sv, move(selection));
    }
    if (auto message = epoch_group_action(*window, action, move(request)); !message.isEmpty())
        show_epoch_notice(window->view(), message);
}

void name_group(Tab& source, Optional<String> previous)
{
    auto* window = qobject_cast<BrowserWindow*>(source.window());
    if (!window || source.is_pinned() || window->is_private() == WebView::IsPrivate::Yes)
        return;
    auto* dialog = new QInputDialog(window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(previous.has_value() ? "Rename group" : "New tab group");
    dialog->setLabelText("Group name");
    dialog->setTextValue(previous.has_value() ? qstring_from_ak_string(*previous) : QString {});
    dialog->setOkButtonText(previous.has_value() ? "Save" : "Create");
    dialog->setWindowModality(Qt::WindowModal);
    QObject::connect(dialog, &QInputDialog::textValueSelected, &source, [&source, window, rename = previous.has_value()](QString const& name) {
        if (source.window() != window)
            return;
        JsonObject data;
        data.set("name"sv, ak_string_from_qstring(name));
        apply_to(source, rename ? "edit"sv : "new"sv, rename ? &source : nullptr, move(data));
    });
    dialog->open();
}

}

void ask_for_epoch_group(Tab& tab)
{
    name_group(tab, {});
}

JsonArray epoch_group_slots(BrowserWindow& window)
{
    if (auto* controller = Groups::get(window))
        return controller->slots_for_save();
    return {};
}

void restore_epoch_groups(BrowserWindow& window, JsonArray const& groups)
{
    if (groups.is_empty())
        return;
    JsonObject request;
    request.set("groups"sv, groups);
    (void)epoch_group_action(window, "refresh"sv, move(request));
}

QString epoch_group_action(BrowserWindow& window, StringView operation, JsonObject request)
{
    auto* groups = Groups::get(window, true);
    if (!groups)
        return "Use a regular window to group tabs";
    return groups->act(operation, move(request));
}

void epoch_groups_changed(TabBar& bar)
{
    if (auto* groups = Groups::get(bar))
        groups->queue();
}

void epoch_group_replace(Tab& before, Tab& after)
{
    if (auto* window = qobject_cast<BrowserWindow*>(before.window())) {
        if (auto* groups = Groups::get(*window))
            groups->replace(before, &after);
    }
}

void epoch_group_detach(Tab& tab)
{
    if (auto* window = qobject_cast<BrowserWindow*>(tab.window())) {
        if (auto* groups = Groups::get(*window))
            groups->replace(tab, nullptr);
    }
    clear_badge(tab);
}

void reveal_epoch_group(TabBar& bar, int index)
{
    if (auto* groups = Groups::get(bar))
        groups->reveal(index);
}

void paint_epoch_group_mark(QPainter& painter, Tab& tab, QRectF const& shape, bool vertical)
{
    if (!tab.property("epochGrouped").toBool())
        return;
    auto color = tab.property("epochGroupColor").value<QColor>();
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    if (vertical)
        painter.drawRoundedRect(QRectF(shape.left() + 1, shape.top() + 5, 3, shape.height() - 10), 1.5, 1.5);
    else
        painter.drawRoundedRect(QRectF(shape.left() + 6, shape.bottom() - 3, shape.width() - 12, 2.5), 1.25, 1.25);
    painter.restore();
}

bool paint_epoch_group_name(QPainter& painter, Tab& tab, QRect& contents, QFont const& font)
{
    auto label = tab.property("epochGroupLabel").toString();
    if (label.isEmpty() || contents.width() < 30)
        return false;
    bool folded = tab.property("epochGroupFolded").toBool();
    QFont badge_font(font);
    badge_font.setPixelSize(11);
    badge_font.setWeight(QFont::DemiBold);
    QFontMetrics metrics(badge_font);
    auto limit = folded ? contents.width() : min(84, max(32, contents.width() / 2));
    int width = min(limit, metrics.horizontalAdvance(label) + 13);
    QRect badge(contents.left(), contents.center().y() - 9, width, 19);
    auto color = tab.property("epochGroupColor").value<QColor>();
    painter.save();
    painter.setFont(badge_font);
    painter.setBrush(color);
    painter.setPen(Qt::NoPen);
    painter.drawRoundedRect(badge, 6, 6);
    painter.setPen(QColor(30, 26, 22));
    painter.drawText(badge, Qt::AlignCenter | Qt::TextSingleLine, metrics.elidedText(label, folded ? Qt::ElideMiddle : Qt::ElideRight, width - 10));
    painter.restore();
    contents.setLeft(badge.right() + 6);
    if (tab.property("epochBadgeEnd").toInt() != width)
        tab.setProperty("epochBadgeEnd", width);
    return folded || contents.width() < 21;
}

bool epoch_group_pressed(Tab& tab, int x)
{
    auto width = tab.property("epochBadgeEnd").toInt();
    if (!width || x < 0 || x > width + 10 || tab.property("epochGroupLabel").toString().isEmpty())
        return false;
    apply_to(tab, "fold"sv, &tab);
    return true;
}

void ungroup_epoch_tabs(Tab& tab)
{
    apply_to(tab, "ungroup"sv, &tab);
}

void add_epoch_group_menu(QMenu& menu, Tab& tab)
{
    auto* groups_menu = menu.addMenu("Tab group");
    QObject::connect(&menu, &QMenu::aboutToShow, &tab, [&tab, groups_menu] {
        auto* window = qobject_cast<BrowserWindow*>(tab.window());
        groups_menu->menuAction()->setVisible(window && window->is_private() == WebView::IsPrivate::No);
        groups_menu->setEnabled(!tab.is_pinned());
    });
    QObject::connect(groups_menu, &QMenu::aboutToShow, &tab, [&tab, groups_menu] {
        groups_menu->clear();
        auto* window = qobject_cast<BrowserWindow*>(tab.window());
        if (!window)
            return;
        auto* controller = Groups::get(*window);
        auto current = controller ? controller->group_of(tab) : -1;
        if (current >= 0) {
            auto const& group = controller->groups()[current];
            auto name = qstring_from_ak_string(group.name).replace('&', "&&");
            groups_menu->addAction(swatch(group.color), name)->setEnabled(false);
            if (group.members.size() > 1)
                groups_menu->addAction(group.folded ? "Expand group" : "Collapse group", &tab, [&tab] { apply_to(tab, "fold"sv, &tab); });
            groups_menu->addAction("Rename…", &tab, [&tab, previous = group.name] { name_group(tab, previous); });
            auto* submenu = groups_menu->addMenu("Color");
            for (int i = 0; i < static_cast<int>(sizeof(colors) / sizeof(*colors)); ++i) {
                auto* item = submenu->addAction(swatch(i), colors[i].name, &tab, [&tab, i] {
                    JsonObject request;
                    request.set("color"sv, i);
                    apply_to(tab, "edit"sv, &tab, move(request));
                });
                item->setCheckable(true);
                item->setChecked(i == group.color);
            }
            groups_menu->addAction("Remove from group", &tab, [&tab] { apply_to(tab, "remove"sv); });
            groups_menu->addAction("Ungroup tabs", &tab, [&tab] { apply_to(tab, "ungroup"sv, &tab); });
            groups_menu->addSeparator();
        }
        groups_menu->addAction("New group…", &tab, [&tab] { ask_for_epoch_group(tab); });
        if (controller) {
            for (int i = 0; i < controller->groups().size(); ++i) {
                auto const& group = controller->groups()[i];
                if (i == current || group.members.isEmpty() || !group.members.first())
                    continue;
                auto label = qstring_from_ak_string(group.name).replace('&', "&&");
                groups_menu->addAction(swatch(group.color), "Add to " + label, &tab, [&tab, member = group.members.first()] {
                    if (member)
                        apply_to(tab, "add"sv, member.data());
                });
            }
        }
        groups_menu->addSeparator();
        groups_menu->addAction("Group ungrouped tabs by site", &tab, [&tab] { apply_to(tab, "sites"sv); });
        if (controller && !controller->groups().isEmpty())
            groups_menu->addAction("Expand all groups", &tab, [&tab] { apply_to(tab, "expand"sv); });
    });
}

}
