/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/CloseReview.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabActions.h>
#include <Epoch/TabGroups.h>
#include <Epoch/Temporary.h>
#include <LibURL/Parser.h>
#include <LibWebView/Omnibox.h>
#include <LibWebView/Settings.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/LocationEdit.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>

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
    request.set("pairs"sv, epoch_split_slots(window));
    auto reply = Epoch::answer("split:batch"sv, move(request));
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
    restore_epoch_splits(target, plan.get_array("pairs"sv).value(), tabs);
}

struct SavedTab {
    QPointer<Tab> tab;
    URL::URL url;
};

void review_close(BrowserWindow& window, StringView operation, JsonArray rows)
{
    if (!rows.size()) {
        show_epoch_notice(window.view(), operation == "close-right"sv ? "No tabs to close on the right" : "No other tabs to close");
        return;
    }
    if (auto* existing = window.findChild<QDialog*>("epochReviewClose"); existing && existing->isVisible()) {
        existing->raise();
        return;
    }

    auto* dialog = new QDialog(&window);
    dialog->setObjectName("epochReviewClose");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowModality(Qt::WindowModal);
    if (window.testAttribute(Qt::WA_DontShowOnScreen))
        dialog->setAttribute(Qt::WA_DontShowOnScreen);
    dialog->setWindowTitle("Epoch Next");
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(23, 21, 23, 19);
    layout->setSpacing(12);
    auto* heading = new QLabel(operation == "close-right"sv ? "Close tabs to the right" : "Close other tabs", dialog);
    heading->setStyleSheet("font-weight:600; font-size:19px;");
    layout->addWidget(heading);
    auto* detail = new QLabel(epoch_has_split(*window.current_tab()) ? "This split and pinned tabs stay open." : "This tab and pinned tabs stay open.", dialog);
    if (window.is_private() == WebView::IsPrivate::No)
        detail->setText(detail->text() + " Undo with /reopen.");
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
        auto stale = [&] { show_epoch_notice(host->view(), "Tabs changed. Review them again."); };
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
        close_epoch_selection(*host, picked);
    });
    update();
    dialog->resize(508, qBound(235, 174 + list->count() * 43, 528));
    dialog->show();
}

// This popup owns no browsing state. Resolve a destination or a live tab only
// when the user confirms it, so cancelling never touches the tab strip.
class NewTabPicker final : public QDialog {
public:
    explicit NewTabPicker(BrowserWindow& window)
        : QDialog(&window, Qt::Popup | Qt::FramelessWindowHint)
        , m_window(window)
    {
        setObjectName("epochNewTabPicker");
        setWindowTitle("New tab");
        setAttribute(Qt::WA_DeleteOnClose);
        setAttribute(Qt::WA_TranslucentBackground);
        auto const& colors = Theme::panel();
        auto* surround = new QVBoxLayout(this);
        surround->setContentsMargins(0, 0, 0, 0);
        auto* card = new QFrame(this);
        card->setObjectName("pickerCard");
        surround->addWidget(card);
        auto* layout = new QVBoxLayout(card);
        layout->setContentsMargins(8, 8, 8, 8);
        layout->setSpacing(6);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(9, 0, 9, 0);
        auto* icon = new QLabel(card);
        icon->setPixmap(create_chrome_icon(ChromeIcon::NewTab, Theme::accent()).pixmap(19, 19));
        header->addWidget(icon);
        m_entry = new NativeTextEditingLineEdit(card);
        m_entry->setPlaceholderText("Search, enter an address or switch tabs");
        m_entry->setAccessibleName("New tab or switch tabs");
        m_entry->setClearButtonEnabled(true);
        m_entry->installEventFilter(this);
        header->addWidget(m_entry, 1);
        auto* close = new QPushButton("Esc", card);
        close->setAccessibleName("Close address bar");
        close->setAutoDefault(false);
        close->setFocusPolicy(Qt::NoFocus);
        header->addWidget(close);
        layout->addLayout(header);
        m_results = new QListWidget(card);
        m_results->setAccessibleName("Destinations");
        m_results->setFocusPolicy(Qt::NoFocus);
        m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_results->setTextElideMode(Qt::ElideRight);
        m_results->setUniformItemSizes(true);
        m_results->setIconSize({ 16, 16 });
        layout->addWidget(m_results);
        setStyleSheet(QStringLiteral(R"CSS(
            QFrame#pickerCard { background:%1; border:1px solid %2; border-radius:14px }
            QLineEdit { color:%3; font-size:17px; background:transparent; min-height:40px; border:none; padding-left:6px }
            QPushButton { color:%4; background:transparent; border:1px solid %2; border-radius:6px; padding:4px 7px; font-size:11px }
            QPushButton:hover { background:%5; color:%3 }
            QListWidget { background:transparent; border:none; outline:none; color:%3; font-size:13px }
            QListWidget::item { height:40px; border-radius:7px; padding-left:8px; padding-right:8px }
            QListWidget::item:selected, QListWidget::item:hover { background:%5; color:%3 }
        )CSS")
                          .arg(colors.surface.name(), colors.edge.name(QColor::HexArgb), colors.text.name(), colors.muted.name(), colors.control.name(QColor::HexArgb)));

        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_entry, &QLineEdit::textChanged, this, [this] { refresh(); });
        connect(m_entry, &QLineEdit::returnPressed, this, [this] { choose(m_results->currentRow()); });
        connect(m_results, &QListWidget::itemClicked, this, [this](auto* item) { choose(m_results->row(item)); });
        refresh();
        m_entry->setFocus();
    }

private:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (object == m_entry && event->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent*>(event)->key();
            if (key == Qt::Key_Up || key == Qt::Key_Down) {
                auto count = m_results->count();
                m_results->setCurrentRow((m_results->currentRow() + count + (key == Qt::Key_Down ? 1 : -1)) % count);
                return true;
            }
            if (key == Qt::Key_Escape) {
                reject();
                return true;
            }
        }
        return QDialog::eventFilter(object, event);
    }

    void refresh()
    {
        m_results->clear();
        m_matches.clear();
        auto text = m_entry->text().trimmed();
        auto const& colors = Theme::panel();
        auto is_search = !text.isEmpty() && WebView::classify_user_input_ignoring_local_files(ak_string_from_qstring(text)).classification == WebView::UserInputClassification::Search;
        auto action = text.isEmpty() ? QStringLiteral("New tab") : (is_search ? "Search   " : "Open   ") + text;
        m_results->addItem(new QListWidgetItem(create_chrome_icon(is_search ? ChromeIcon::Search : ChromeIcon::NewTab, Theme::accent()), action));

        auto words = text.simplified().split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < m_window.tab_count(); ++i) {
            auto* tab = m_window.tab_at(i);
            if (!tab || tab == m_window.current_tab())
                continue;
            auto address = qstring_from_ak_string(tab->url().serialize_for_display());
            auto title = tab->title();
            auto label = title.isEmpty() || title == address ? address : title + "   ·   " + address;
            if (!std::all_of(words.begin(), words.end(), [&](auto const& word) { return label.contains(word, Qt::CaseInsensitive); }))
                continue;
            auto icon = tab->favicon_on_panel();
            if (icon.isNull())
                icon = create_chrome_icon(ChromeIcon::AllTabs, colors.muted);
            auto* item = new QListWidgetItem(icon, "Switch to tab    " + label, m_results);
            item->setData(Qt::AccessibleTextRole, "Switch to tab " + label);
            m_matches.append(tab);
        }
        m_results->setCurrentRow(0);
        auto room = m_window.screen()->availableGeometry();
        auto width = qMin(620, qMin(room.width(), m_window.width()) - 32);
        auto rows = qBound(1, (qMin(room.height(), m_window.height()) - 100) / 40, 8);
        m_results->setFixedHeight(qMin(rows, m_results->count()) * 40);
        setFixedSize(width, sizeHint().height());
        auto where = m_window.mapToGlobal(QPoint((m_window.width() - width) / 2, m_window.height() / 6));
        move(qBound(room.left(), where.x(), room.right() + 1 - width), qBound(room.top(), where.y(), room.bottom() + 1 - height()));
    }

    void choose(int row)
    {
        if (!isVisible() || row < 0)
            return;
        if (row > 0) {
            // A tab can be closed, moved or reordered while the popup is open.
            auto target = m_matches.at(row - 1);
            auto index = target ? m_window.tab_index(target) : -1;
            if (index < 0) {
                refresh();
                return;
            }
            accept();
            m_window.activate_tab(index);
            return;
        }

        auto input = ak_string_from_qstring(m_entry->text().trimmed());
        accept();
        if (input.is_empty()) {
            m_window.open_new_tab();
            return;
        }
        auto kind = WebView::classify_user_input(input).classification == WebView::UserInputClassification::Search
            ? WebView::OmniboxDestinationKind::Search
            : WebView::OmniboxDestinationKind::URL;
        auto url = WebView::url_for_omnibox_destination(input, kind, Application::settings().search_engine_settings().engine, WebView::AppendTLD::No);
        auto& tab = m_window.create_new_tab(Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::end());
        tab.location_edit().on_navigation(AK::move(input), AK::move(url), kind);
    }

    BrowserWindow& m_window;
    NativeTextEditingLineEdit* m_entry { nullptr };
    QListWidget* m_results { nullptr };
    QList<QPointer<Tab>> m_matches;
};

}

void show_epoch_new_tab_picker(BrowserWindow& window)
{
    if (auto* open = window.findChild<QDialog*>("epochNewTabPicker"); open && open->isVisible()) {
        open->raise();
        open->findChild<QLineEdit*>()->setFocus();
        return;
    }
    auto* picker = new NewTabPicker(window);
    picker->show();
}

bool handle_epoch_window_action(BrowserWindow& window, Tab& tab, StringView action)
{
    auto& view = tab.view();
    if (action.is_one_of("close-others"sv, "close-right"sv, "move-window"sv)) {
        auto plan = window_plan(window, action);
        if (!plan.has_value() || !plan->get_bool("ok"sv).value_or(false)) {
            auto message = plan.has_value() ? plan->get_string("message"sv) : Optional<String> {};
            show_epoch_notice(view, qstring_from_ak_string(message.value_or("Couldn’t read this tab layout"_string)));
        } else if (action == "move-window"sv) {
            move_to_window(window, *plan);
        } else {
            review_close(window, action, plan->get_array("rows"sv).value());
        }
    } else if (action == "ungroup"sv) {
        if (window.is_private() == WebView::IsPrivate::Yes || !tab.property("epochGrouped").toBool())
            show_epoch_notice(view, "This tab is outside a group");
        else
            ungroup_epoch_tabs(tab);
    } else if (action == "open-file"sv) {
        window.open_file();
    } else if (action == "temporary"sv) {
        open_epoch_temporary_window(view);
    } else if (action == "present"sv) {
        toggle_epoch_presentation(window);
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
            show_epoch_notice(view, "Translation is unavailable on this page");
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
            show_epoch_notice(view, "Blocking controls are unavailable on this page");
        } else if (Application::settings().set_content_blocker_enabled_for_site(*snapshot.site, !snapshot.enabled()).is_error()) {
            show_epoch_notice(view, "Couldn’t change content blocking");
        } else {
            view.reload();
            show_epoch_notice(view, snapshot.enabled() ? "Blocking off for this site" : "Blocking on for this site");
        }
    } else {
        return false;
    }
    return true;
}

}
