/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabSleep.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace Ladybird {

namespace {

struct Candidate {
    u64 id;
    String address;
};

// One bounded request per batch, including a final check on the Hub side.
// No other view that happens to share a renderer is included.
QSet<u64> consult_hub(Vector<Candidate> const& candidates, bool apply)
{
    QSet<u64> result;
    for (size_t start = 0; start < candidates.size(); start += 128) {
        auto* hub = HubConnection::the_if_connected();
        if (!hub)
            break;
        Vector<u64> views;
        Vector<String> addresses;
        for (size_t i = start; i < min(start + 128, candidates.size()); ++i) {
            auto const& item = candidates[i];
            views.append(item.id);
            addresses.append(item.address);
        }
        for (auto id : hub->epoch_sleep_tabs(move(views), move(addresses), apply))
            result.insert(id);
    }
    return result;
}

QSet<int> split_members(BrowserWindow& window)
{
    QSet<int> paired;
    auto pairs = epoch_split_slots(window);
    for (auto const& entry : pairs.values()) {
        auto const& pair = entry.as_object();
        paired.insert(pair.get_integer<int>("left"sv).value_or(-1));
        paired.insert(pair.get_integer<int>("right"sv).value_or(-1));
    }
    return paired;
}

bool may_sleep(Tab& tab, BrowserWindow& window, bool split)
{
    return !split && &tab != window.current_tab() && tab.may_be_discarded() && !tab.needs_attention()
        && !tab.view().is_loading() && tab.view().is_private() == WebView::IsPrivate::No
        && tab.url().scheme().is_one_of("http"sv, "https"sv) && !tab.url().includes_credentials();
}

}

SleepReview epoch_sleep_review(BrowserWindow& window, bool duplicates)
{
    SleepReview review;
    if (window.is_private() == WebView::IsPrivate::Yes || !window.current_tab() || window.tab_count() > 2048) {
        review.error = "Use a regular window with up to 2,048 tabs.";
        return review;
    }
    auto paired = split_members(window);
    Vector<Candidate> candidates;
    QHash<u64, QPointer<Tab>> by_view;
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab->is_loaded()) {
            ++review.asleep;
            continue;
        }
        ++review.loaded;
        auto id = tab->view().view_id();
        by_view.insert(id, tab);
        if (may_sleep(*tab, window, paired.contains(i)) && tab->url().serialize().bytes().size() <= 4096)
            candidates.append(Candidate { id, tab->url().serialize() });
    }
    auto eligible = consult_hub(candidates, false);
    JsonArray tabs;
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if (!tab->is_loaded() || !tab->url().scheme().is_one_of("http"sv, "https"sv) || tab->url().includes_credentials())
            continue;
        auto id = tab->view().view_id();
        auto url = tab->url().serialize();
        if (!by_view.contains(id) || url.bytes().size() > 4096)
            continue;
        JsonObject row;
        row.set("view"sv, id);
        row.set("url"sv, move(url));
        row.set("active"sv, tab == window.current_tab());
        row.set("pinned"sv, tab->is_pinned());
        row.set("split"sv, paired.contains(i));
        row.set("recent"sv, static_cast<u64>(tab->property("epochVisited").toULongLong()));
        row.set("eligible"sv, eligible.contains(id));
        tabs.must_append(move(row));
    }
    JsonObject input;
    input.set("tabs"sv, move(tabs));
    input.set("duplicates"sv, duplicates);
    auto result = Epoch::answer("sleep:plan"sv, move(input));
    if (!result.has_value() || !result->is_object() || !result->as_object().has("choices"sv)) {
        review.error = "Couldn’t read this window. Try again.";
        return review;
    }
    auto choices = result->as_object().get_array("choices"sv);
    for (auto const& entry : choices->values()) {
        auto const& item = entry.as_object();
        auto id = item.get_integer<u64>("view"sv).value_or(0);
        auto tab = by_view.value(id);
        if (!tab || !tab->is_loaded() || tab->view().view_id() != id || !eligible.contains(id))
            continue;
        auto host = qstring_from_ak_string(item.get_string("host"sv).value_or(String {}));
        auto title = tab->title().left(300).simplified();
        review.choices.append(SleepChoice { id, window.tab_index(tab.data()) + 1, tab->url().serialize(), title.isEmpty() ? host : title, host, tab->favicon(), item.get_bool("duplicate"sv).value_or(false) });
    }
    return review;
}

size_t request_epoch_sleep(BrowserWindow& window, Vector<SleepChoice> const& selection, bool duplicates)
{
    if (selection.is_empty() || selection.size() > 2048)
        return 0;
    // Another copy of a duplicate could have closed or changed during review.
    // Recompute keepers and only accept previously approved identities.
    auto fresh = epoch_sleep_review(window, duplicates);
    QHash<u64, String> selected;
    for (auto const& item : selection)
        selected.insert(item.view_id, item.address);
    Vector<Candidate> batch;
    for (auto const& current : fresh.choices) {
        if (selected.contains(current.view_id) && selected.value(current.view_id) == current.address)
            batch.append(Candidate { current.view_id, current.address });
    }
    return consult_hub(batch, true).size();
}

void show_epoch_sleep_review(BrowserWindow& window, bool duplicates)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return;
    if (auto* existing = window.findChild<QDialog*>("epochSleepDialog"); existing && existing->isVisible()) {
        existing->raise();
        return;
    }
    auto review = epoch_sleep_review(window, duplicates);
    if (!review.error.isEmpty()) {
        show_epoch_notice(window.view(), review.error);
        return;
    }
    auto* dialog = new QDialog(&window);
    dialog->setObjectName("epochSleepDialog");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (window.testAttribute(Qt::WA_DontShowOnScreen))
        dialog->setAttribute(Qt::WA_DontShowOnScreen);
    dialog->setWindowTitle(duplicates ? "Duplicate tabs" : "Background tabs");
    dialog->setWindowModality(Qt::WindowModal);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(25, 22, 25, 21);
    layout->setSpacing(14);
    auto* heading = new QLabel(duplicates ? "Sleep duplicate tabs" : "Sleep background tabs", dialog);
    heading->setStyleSheet("font-size:21px;font-weight:600;");
    layout->addWidget(heading);
    auto* description = new QLabel(duplicates
            ? "Keep one loaded copy of each address. Selected tabs stay in the strip and reload when you return."
            : "Free memory without closing tabs. Each tab reloads when you return. Pinned tabs, split views, active media and detected form edits stay awake.",
        dialog);
    description->setWordWrap(true);
    description->setStyleSheet("font-size:13px;");
    layout->addWidget(description);
    auto* summary = new QHBoxLayout;
    auto* counts = new QLabel(QString("%1 loaded   ·   %2 asleep   ·   %3 eligible").arg(review.loaded).arg(review.asleep).arg(review.choices.size()), dialog);
    counts->setStyleSheet("font-size:12px;font-weight:550;");
    summary->addWidget(counts);
    summary->addStretch();
    auto* toggle = new QPushButton("Select none", dialog);
    toggle->setObjectName("epochToggleSleep");
    toggle->setFlat(true);
    toggle->setAutoDefault(false);
    summary->addWidget(toggle);
    layout->addLayout(summary);

    auto* list = new QListWidget(dialog);
    list->setObjectName("epochSleepChoices");
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setUniformItemSizes(true);
    list->setAlternatingRowColors(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setStyleSheet("QListWidget{border:1px solid rgba(140,130,120,56);border-radius:11px;padding:4px;} QListWidget::item{padding:10px 8px;}");
    list->setAccessibleName("Tabs to sleep");
    for (auto const& tab : review.choices) {
        auto label = QString("Tab %1    ").arg(tab.number);
        if (!duplicates && tab.duplicate)
            label += QStringLiteral("Duplicate  ·  ");
        label += tab.host;
        if (tab.title != tab.host)
            label += "   —   " + tab.title;
        auto* item = new QListWidgetItem(tab.icon, label, list);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setToolTip("<qt>" + tab.title.toHtmlEscaped() + "<br>" + tab.host.toHtmlEscaped() + "</qt>");
    }
    layout->addWidget(list, 1);
    auto* empty = new QLabel(duplicates ? "No extra copies are safe to sleep." : "No background tabs are ready to sleep.", dialog);
    empty->setStyleSheet("padding:22px 0;font-weight:550;");
    empty->setAlignment(Qt::AlignCenter);
    layout->addWidget(empty);
    bool any = list->count() > 0;
    empty->setVisible(!any);
    list->setVisible(any);
    toggle->setVisible(any);
    if (any)
        list->setMinimumHeight(qBound(68, list->count() * 40 + 18, 272));

    auto* actions = new QHBoxLayout;
    actions->addStretch();
    auto* cancel = new QPushButton(any ? "Cancel" : "Done", dialog);
    cancel->setAutoDefault(false);
    actions->addWidget(cancel);
    auto* confirm = new QPushButton(dialog);
    confirm->setObjectName("epochConfirmSleep");
    confirm->setStyleSheet("QPushButton{background:#ff803d;color:#20160e;font-weight:600;padding:8px 18px;border:0;border-radius:8px;} QPushButton:disabled{background:#b4aca6;color:#423b36;}");
    confirm->setVisible(any);
    confirm->setDefault(any);
    actions->addWidget(confirm);
    layout->addLayout(actions);
    auto update = [list, confirm, toggle] {
        int n = 0;
        for (int i = 0; i < list->count(); ++i)
            n += list->item(i)->checkState() == Qt::Checked;
        confirm->setText(n == 1 ? "Sleep 1 tab" : QString("Sleep %1 tabs").arg(n));
        confirm->setEnabled(n > 0);
        toggle->setText(n == list->count() ? "Select none" : "Select all");
    };
    QObject::connect(list, &QListWidget::itemChanged, dialog, update);
    QObject::connect(toggle, &QPushButton::clicked, dialog, [list, update] {
        QSignalBlocker const guard(list);
        auto state = Qt::Unchecked;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Unchecked)
                state = Qt::Checked;
        }
        for (int i = 0; i < list->count(); ++i)
            list->item(i)->setCheckState(state);
        update();
    });
    QObject::connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, dialog, [dialog, list, host = QPointer<BrowserWindow>(&window), duplicates, choices = move(review.choices)] {
        if (!host || !host->current_tab())
            return;
        Vector<SleepChoice> selected;
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->checkState() == Qt::Checked)
                selected.append(choices[i]);
        }
        auto count = request_epoch_sleep(*host, selected, duplicates);
        dialog->accept();
        if (host && host->current_tab()) {
            auto message = count == 0 ? QStringLiteral("Tabs changed. Nothing was put to sleep.")
                : count == 1          ? QStringLiteral("Putting 1 tab to sleep")
                                      : QString("Putting %1 tabs to sleep").arg(count);
            show_epoch_notice(host->view(), message);
        }
    });
    update();
    dialog->resize(536, dialog->sizeHint().height());
    dialog->open();
}

}
