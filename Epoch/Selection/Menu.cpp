/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Random.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CloseReview.h>
#include <Epoch/Presentation.h>
#include <Epoch/Selection/Plan.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <Epoch/TabVolume.h>
#include <QApplication>
#include <QInputDialog>
#include <QMenu>
#include <UI/Qt/Application.h>
#include <UI/Qt/BookmarkStore.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/TabBar.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird::Selection {

namespace {

using State = std::shared_ptr<Snapshot>;

QString count(qsizetype n)
{
    return n == 1 ? QStringLiteral("1 tab") : QStringLiteral("%1 tabs").arg(n);
}

void item(QMenu& menu, State const& state, QString const& label, auto action)
{
    menu.addAction(label, &menu, [state, action] {
        if (!state->current())
            return state->warn();
        action(*state->window, *state);
    });
}

void bookmark(BrowserWindow& window, Snapshot const& state)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    auto& store = Application::bookmark_store();
    JsonArray rows;
    QSet<QString> seen;
    auto now = UnixDateTime::now().milliseconds_since_epoch();
    QString folder;
    for (auto const& tab : state.members("bookmark"sv)) {
        auto const& url = tab->epoch_snapshot_url();
        if (!url.host().has_value())
            continue;
        auto address = url.serialize();
        auto text = qstring_from_ak_string(address);
        if (seen.contains(text) || store.is_bookmarked(url))
            continue;
        seen.insert(text);
        auto title = tab->title().trimmed();
        if (title.isEmpty())
            title = qstring_from_ak_string(url.serialized_host());
        if (folder.isEmpty())
            folder = title.left(64);
        JsonObject row;
        row.set("id"sv, generate_random_uuid());
        row.set("dateAdded"sv, now);
        row.set("lastModified"sv, now);
        row.set("type"sv, "bookmark"sv);
        row.set("title"sv, ak_string_from_qstring(title.left(1024)));
        row.set("url"sv, AK::move(address));
        rows.must_append(AK::move(row));
    }
    if (!rows.size())
        return show_epoch_notice(window.view(), "These pages are already bookmarked");
    if (rows.size() > 1)
        folder += QStringLiteral(" + %1").arg(rows.size() - 1);
    // One atomic store write, one observer notification, no favicon fetch.
    if (!store.import_items(rows, ak_string_from_qstring(folder)))
        return show_epoch_notice(window.view(), "Couldn’t save these bookmarks");
    show_epoch_notice(window.view(), "Bookmarked " + count(rows.size()) + "   ·   " + folder);
}

void group(Snapshot const& state, StringView action, JsonObject request = {})
{
    request.set("selected"sv, *state.plan.get_array("group"sv));
    auto message = epoch_group_action(*state.window, action, AK::move(request));
    if (!message.isEmpty())
        show_epoch_notice(state.window->view(), message);
}

void group_menu(QMenu& menu, State const& state)
{
    auto loose = state->members("group"sv);
    if (loose.size() < 2)
        return;
    item(menu, state, "Add " + count(loose.size()) + " to new group…", [state](BrowserWindow& host, Snapshot const&) {
        auto* dialog = new QInputDialog(&host);
        dialog->setObjectName("epochGroupSelection");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowModality(Qt::WindowModal);
        dialog->setWindowTitle("New tab group");
        dialog->setLabelText("Group name");
        dialog->setOkButtonText("Create");
        QObject::connect(dialog, &QInputDialog::textValueSelected, dialog, [state](QString const& name) {
            if (!state->current())
                return state->warn();
            JsonObject request;
            request.set("name"sv, ak_string_from_qstring(name));
            group(*state, "new"sv, AK::move(request));
        });
        dialog->open();
    });
    auto const& strip = *state->input.get_object("strip"sv);
    auto groups = strip.get_array("groups"sv);
    if (!groups.has_value() || groups->is_empty())
        return;
    auto* choices = menu.addMenu("Move " + count(loose.size()) + " to group");
    int i = 0;
    for (auto const& value : groups->values()) {
        auto name = qstring_from_ak_string(value.as_object().get_string("name"sv).value()).replace("&", "&&");
        item(*choices, state, name, [index = i++](BrowserWindow&, Snapshot const& set) {
            JsonObject request;
            request.set("group"sv, index);
            group(set, "add"sv, AK::move(request));
        });
    }
    if (std::any_of(loose.cbegin(), loose.cend(), [](auto const& tab) { return tab->property("epochGrouped").toBool(); })) {
        choices->addSeparator();
        item(*choices, state, "Remove from groups", [](BrowserWindow&, Snapshot const& set) { group(set, "remove"sv); });
    }
}

void move_menu(QMenu& menu, State const& state)
{
    if (!state->plan.get_integer<int>("afterMove"sv).has_value())
        return;
    auto what = "Move " + count(state->picked.size());
    menu.addSeparator();
    item(menu, state, what + " to new window", [](BrowserWindow&, Snapshot const& set) { set.transfer(nullptr); });
    QMenu* choices = nullptr;
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* host = qobject_cast<BrowserWindow*>(widget);
        if (!host || host == state->window || !host->isVisible() || host->is_private() == WebView::IsPrivate::Yes
            || !host->current_tab() || !host->can_change_tab_set() || epoch_presenting(*host))
            continue;
        if (!choices)
            choices = menu.addMenu(what + " to window");
        auto title = host->current_tab()->title().simplified().left(54).replace("&", "&&");
        auto label = QStringLiteral("%1    ·    %2").arg(title.isEmpty() ? QStringLiteral("Window") : title, count(host->tab_count()));
        item(*choices, state, label, [peer = QPointer<BrowserWindow>(host)](BrowserWindow&, Snapshot const& set) {
            if (peer)
                set.transfer(peer);
            else
                set.warn();
        });
    }
}

void close(BrowserWindow& host, Snapshot const& set)
{
    auto positions = set.plan.get_array("close"sv);
    if (!positions.has_value() || positions->is_empty())
        return;
    if (positions->size() == static_cast<size_t>(host.tab_count())) {
        host.close();
        return;
    }
    if (positions->size() == 1) {
        host.request_to_close_tab(positions->at(0).as_integer<int>());
        return;
    }
    auto survivor = set.plan.get_integer<int>("afterClose"sv);
    if (!survivor.has_value())
        return;
    QList<bool> picks(host.tab_count(), false);
    for (auto const& value : positions->values())
        picks[value.as_integer<int>()] = true;
    close_epoch_selection(host, picks, host.tab_at(*survivor));
}

}

QMenu* menu(std::shared_ptr<Snapshot> const& state)
{
    auto* menu = new QMenu(state->window);
    menu->setObjectName("epochSelectionMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto n = state->picked.size();
    if (state->plan.has_array("compare"sv)) {
        item(*menu, state, "Compare " + count(n), [](BrowserWindow& host, Snapshot const& set) {
            compare(host, set.picked);
        });
    }
    if (state->plan.has_array("split"sv)) {
        item(*menu, state, "View side by side", [](BrowserWindow& host, Snapshot const& set) {
            auto* active = host.current_tab();
            auto* other = active == set.picked.first() ? set.picked.last().data() : set.picked.first().data();
            if (auto notice = epoch_split_action(*active, "join"sv, other); !notice.isEmpty())
                show_epoch_notice(host.view(), notice);
        });
        menu->addSeparator();
    }
    bool pin = state->plan.get_bool("pin"sv).value_or(false);
    item(*menu, state, (pin ? "Pin " : "Unpin ") + count(n), [pin](BrowserWindow& host, Snapshot const& set) {
        auto deferred = host.tab_widget().defer_tab_updates();
        if (pin) {
            for (auto const& tab : set.picked)
                host.pin_tab(*tab);
        } else {
            for (auto it = set.picked.crbegin(); it != set.picked.crend(); ++it)
                host.unpin_tab(**it);
        }
    });
    auto sound = state->members("sound"sv);
    if (!sound.isEmpty()) {
        bool mute = state->plan.get_bool("mute"sv).value_or(false);
        item(*menu, state, (mute ? "Mute " : "Unmute ") + count(sound.size()), [mute](BrowserWindow&, Snapshot const& set) {
            for (auto const& tab : set.members("sound"sv))
                set_epoch_tab_muted(*tab, mute);
        });
    }
    group_menu(*menu, state);
    auto bookmarks = state->members("bookmark"sv);
    if (!bookmarks.isEmpty())
        item(*menu, state, "Bookmark " + count(bookmarks.size()), bookmark);
    move_menu(*menu, state);
    auto closable = state->members("close"sv).size();
    if (closable) {
        menu->addSeparator();
        auto label = closable == n ? "Close " + count(closable) : QStringLiteral("Close %1 unpinned %2").arg(closable).arg(closable == 1 ? "tab" : "tabs");
        item(*menu, state, label, close);
    }
    return menu;
}

}
