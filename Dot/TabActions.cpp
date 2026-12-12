/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <Dot/BrowserTools.h>
#include <Dot/Dot.h>
#include <Dot/Presentation.h>
#include <Dot/SplitView.h>
#include <Dot/TabActions.h>
#include <Dot/TabGroups.h>
#include <Dot/Temporary.h>
#include <LibURL/Parser.h>
#include <LibWebView/Settings.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

namespace {

Optional<JsonObject> window_plan(BrowserWindow& window, StringView operation)
{
    JsonObject request;
    request.set("op"sv, MUST(String::from_utf8(operation)));
    request.set("private"sv, window.is_private() == WebView::IsPrivate::Yes);
    request.set("active"sv, window.tab_index(window.current_tab()));
    request.set("count"sv, window.tab_count());
    request.set("pinned"sv, window.pinned_tab_count());
    request.set("pairs"sv, dot_split_slots(window));
    auto reply = Dot::answer("split:batch"sv, move(request));
    if (!reply.has_value() || !reply->is_object())
        return {};
    return reply.release_value().as_object();
}

void move_to_window(BrowserWindow& window, JsonObject const& plan)
{
    auto indices = plan.get_array("tabs"sv);
    if (!indices.has_value() || !indices->size() || indices->size() > 2)
        return;

    // Move the existing views in strip order. No URL is reloaded and neither
    // renderer loses its page, navigation history or media session.
    auto first = (*indices)[0].as_integer<int>();
    auto* peer = indices->size() == 2 ? window.tab_at((*indices)[1].as_integer<int>()) : nullptr;
    auto& target = window.detach_tab_to_new_window(first, window.mapToGlobal(QPoint(window.width() / 4, window.height() / 4)));
    if (!peer)
        return;
    window.move_tab_to_window(window.tab_index(peer), target, target.tab_count());
    if (target.tab_count() != 2)
        return;
    target.activate_tab(plan.get_integer<int>("focus"sv).value_or(0));
    JsonArray tabs;
    for (int i = 0; i < 2; ++i) {
        JsonObject record;
        record.set("url"sv, target.tab_at(i)->url().serialize());
        tabs.must_append(move(record));
    }
    restore_dot_splits(target, plan.get_array("pairs"sv).value(), tabs);
}

struct SavedTab {
    QPointer<Tab> tab;
    URL::URL url;
};

void review_close(BrowserWindow& window, StringView operation, JsonArray rows)
{
    if (!rows.size()) {
        show_dot_notice(window.view(), operation == "close-right"sv ? "No tabs to close on the right" : "No other tabs to close");
        return;
    }
    if (auto* existing = window.findChild<QDialog*>("dotReviewClose"); existing && existing->isVisible()) {
        existing->raise();
        return;
    }

    auto* dialog = new QDialog(&window);
    dialog->setObjectName("dotReviewClose");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::WindowModal);
    if (window.testAttribute(Qt::WA_DontShowOnScreen))
        dialog->setAttribute(Qt::WA_DontShowOnScreen);
    dialog->setWindowTitle("Dot Next");
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(23, 21, 23, 19);
    layout->setSpacing(12);
    auto* heading = new QLabel(operation == "close-right"sv ? "Close tabs to the right" : "Close other tabs", dialog);
    heading->setStyleSheet("font-weight:600; font-size:19px;");
    layout->addWidget(heading);
    auto* detail = new QLabel(dot_has_split(*window.current_tab()) ? "This split and pinned tabs stay open." : "This tab and pinned tabs stay open.", dialog);
    layout->addWidget(detail);
    QVector<SavedTab> original;
    original.reserve(window.tab_count());
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        original.append(SavedTab { tab, tab->url() });
    }

    auto* list = new QListWidget(dialog);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setStyleSheet("QListWidget{border:1px solid rgba(140,130,120,56);border-radius:11px;padding:4px;} QListWidget::item{padding:10px 8px;}");
    for (auto const& group : rows.values()) {
        QStringList names;
        for (auto const& position : group.as_array().values()) {
            auto slot = position.as_integer<int>();
            auto const& saved = original[slot];
            auto title = saved.tab->title().left(160).simplified();
            if (title.isEmpty())
                title = "Untitled";
            names.append(QStringLiteral("%1   %2").arg(slot + 1).arg(title));
        }
        auto* item = new QListWidgetItem(names.join(QStringLiteral("     |     ")), list);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setData(Qt::UserRole, names.size());
        item->setToolTip("<qt>" + names.join("  ·  ").toHtmlEscaped() + "</qt>");
    }
    layout->addWidget(list, 1);
    auto* actions = new QHBoxLayout;
    auto* toggle = new QPushButton(dialog);
    auto* cancel = new QPushButton("Cancel", dialog);
    auto* confirm = new QPushButton(dialog);
    for (auto* button : { toggle, cancel, confirm })
        button->setAutoDefault(false);
    cancel->setDefault(true);
    actions->addWidget(toggle);
    actions->addStretch();
    actions->addWidget(cancel);
    actions->addWidget(confirm);
    layout->addLayout(actions);
    auto update = [list, confirm, toggle] {
        int count = 0;
        bool all = true;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked)
                count += list->item(i)->data(Qt::UserRole).toInt();
            else
                all = false;
        }
        toggle->setText(all ? "Select none" : "Select all");
        confirm->setText(count == 1 ? "Close 1 tab" : QStringLiteral("Close %1 tabs").arg(count));
        confirm->setEnabled(count > 0);
    };
    QObject::connect(list, &QListWidget::itemChanged, dialog, update);
    QObject::connect(toggle, &QPushButton::clicked, dialog, [list, update] {
        QSignalBlocker block(list);
        auto state = Qt::Unchecked;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() != Qt::Checked)
                state = Qt::Checked;
        }
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(state);
        update();
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, dialog, [dialog, list, host = QPointer<BrowserWindow>(&window), active = QPointer<Tab>(window.current_tab()), original = AK::move(original), rows = AK::move(rows), op = MUST(String::from_utf8(operation))] {
        dialog->accept();
        if (!host || !active || host->current_tab() != active)
            return;
        auto stale = [&] { show_dot_notice(host->view(), "Tabs changed. Review them again."); };
        auto fresh = window_plan(*host, op);
        if (!fresh.has_value() || host->tab_count() != original.size() || fresh->get_array("rows"sv).value_or(JsonArray {}).serialized() != rows.serialized())
            return stale();
        // Keep the reviewed tab identities and addresses, even if a page has
        // navigated or moved while the list was open. Revalidate before any close.
        for (int i = 0; i < original.size(); ++i) {
            if (host->tab_at(i) != original[i].tab || original[i].tab->url() != original[i].url)
                return stale();
        }
        QVector<bool> picked(original.size(), false);
        for (int row = 0; row < list->count(); ++row) {
            if (list->item(row)->checkState() != Qt::Checked)
                continue;
            for (auto const& entry : rows[row].as_array().values())
                picked[entry.as_integer<int>()] = true;
        }
        // Use the ordinary close path so pages still get their beforeunload
        // prompts. Don't activate a deferred tab just to close it.
        for (int i = original.size() - 1; host && i >= 0; --i) {
            auto* tab = original[i].tab.data();
            if (!picked[i] || !tab || tab->is_pinned() || tab == host->current_tab() || tab->url() != original[i].url)
                continue;
            if (int slot = host->tab_index(tab); slot >= 0)
                host->request_to_close_tab(slot);
        }
    });
    update();
    dialog->resize(508, qBound(235, 174 + list->count() * 43, 528));
    dialog->show();
}

}

bool handle_dot_window_action(BrowserWindow& window, Tab& tab, StringView action)
{
    auto& view = tab.view();
    if (action.is_one_of("close-others"sv, "close-right"sv, "move-window"sv)) {
        auto plan = window_plan(window, action);
        if (!plan.has_value() || !plan->get_bool("ok"sv).value_or(false)) {
            auto message = plan.has_value() ? plan->get_string("message"sv) : Optional<String> {};
            show_dot_notice(view, qstring_from_ak_string(message.value_or("Couldn’t read this tab layout"_string)));
        } else if (action == "move-window"sv) {
            move_to_window(window, *plan);
        } else {
            review_close(window, action, plan->get_array("rows"sv).value());
        }
    } else if (action == "ungroup"sv) {
        if (window.is_private() == WebView::IsPrivate::Yes || !tab.property("dotGrouped").toBool())
            show_dot_notice(view, "This tab is outside a group");
        else
            ungroup_dot_tabs(tab);
    } else if (action == "open-file"sv) {
        window.open_file();
    } else if (action == "temporary"sv) {
        open_dot_temporary_window(view);
    } else if (action == "present"sv) {
        toggle_dot_presentation(window);
    } else if (action == "fullscreen"sv) {
        if (window.fullscreen_mode().is_api_fullscreen())
            view.exit_fullscreen();
        else
            window.setWindowState(window.windowState() ^ Qt::WindowFullScreen);
    } else if (action == "devtools"sv) {
        // Let the owner select a tool. Never start the DevTools listener here.
        if (auto* menu = Application::the().inspect_menu())
            menu->popup(view.mapToGlobal(QPoint(15, 8)));
    } else if (action == "screenshot-page"sv) {
        view.take_and_save_screenshot(WebContentView::ScreenshotType::Full);
    } else if (action == "translate"sv) {
        if (view.translate_action().isEnabled() && tab.location_edit().on_translate_requested)
            tab.location_edit().on_translate_requested();
        else
            show_dot_notice(view, "Translation is unavailable on this page");
    } else if (action == "site"sv) {
        if (tab.location_edit().on_site_settings_requested)
            tab.location_edit().on_site_settings_requested();
    } else if (action == "block"sv) {
        auto snapshot = view.content_blocking_snapshot();
        if (window.is_private() == WebView::IsPrivate::No && snapshot.state == WebView::ContentBlockingState::Disabled && !view.is_loading()) {
            auto url = URL::Parser::basic_parse("about:settings#blocking"sv).release_value();
            if (!window.activate_tab_with_url(url, URL::ExcludeFragment::No))
                window.new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        } else if (window.is_private() == WebView::IsPrivate::Yes || view.is_loading() || !snapshot.can_toggle()) {
            show_dot_notice(view, "Blocking controls are unavailable on this page");
        } else if (Application::settings().set_content_blocker_enabled_for_site(*snapshot.site, !snapshot.enabled()).is_error()) {
            show_dot_notice(view, "Couldn’t change content blocking");
        } else {
            view.reload();
            show_dot_notice(view, snapshot.enabled() ? "Blocking off for this site" : "Blocking on for this site");
        }
    } else {
        return false;
    }
    return true;
}

}
