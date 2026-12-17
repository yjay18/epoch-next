/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Outline.h>
#include <Epoch/Trail.h>
#include <Epoch/BrowserCards.h>
#include <LibURL/Parser.h>
#include <LibWebView/SessionHistory.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/RemoteView.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace Ladybird {

static bool regular_tab(RemoteView const& view)
{
    return view.is_private() == WebView::IsPrivate::No && view.session_tab_id().has_value();
}

// Use the snapshot the Hub already sends for session restoration. Never
// request another one for background updates, or copy form/POST data.
void epoch_trail_visit(RemoteView& view, WebView::SessionHistorySnapshot const& snapshot)
{
    if (!regular_tab(view) || snapshot.current_used_step_index >= snapshot.used_steps.size())
        return;
    auto step = snapshot.used_steps[snapshot.current_used_step_index];
    auto current = snapshot.entries.last_matching([&](auto const& entry) { return entry.step <= step; });
    if (!current.has_value())
        return;

    JsonObject visit;
    visit.set("tab"sv, *view.session_tab_id());
    auto const& url = current->url;
    if (url.scheme().is_one_of("http"sv, "https"sv))
        BrowserCards::visits_changed();
    if (url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials()
        && url.serialize().bytes().size() <= 4096 && current->document_state.resource.has<Empty>()
        && current->navigation_api_key.length_in_code_units() <= 128) {
        visit.set("key"sv, current->navigation_api_key.to_utf8());
        visit.set("url"sv, url.serialize());
        if (view.url() == url && view.title().length_in_code_units() <= 1024)
            visit.set("title"sv, view.title().to_utf8());
    }
    (void)Epoch::answer("trail:visit"sv, move(visit));
}

void epoch_trail_title(RemoteView& view, URL::URL const& url, String const& title)
{
    if (!regular_tab(view) || url.includes_credentials() || url.serialize().bytes().size() > 4096 || title.bytes().size() > 4096)
        return;
    JsonObject change;
    change.set("tab"sv, *view.session_tab_id());
    change.set("url"sv, url.serialize());
    change.set("title"sv, title);
    (void)Epoch::answer("trail:title"sv, move(change));
}

void epoch_forget_trail(i64 tab)
{
    JsonObject close;
    close.set("tab"sv, tab);
    (void)Epoch::answer("trail:close"sv, move(close));
}

void epoch_clear_trails()
{
    BrowserCards::visits_changed();
    (void)Epoch::answer("trail:clear"sv, JsonObject {});
    clear_epoch_positions();
    for (auto* widget : QApplication::topLevelWidgets()) {
        if (widget->objectName() == "epochTrailDialog" || widget->objectName() == "epochPageOutline" || widget->objectName() == "epochRecallDialog")
            widget->close();
    }
}

namespace {

constexpr int row_height = 54;
constexpr int address_role = Qt::UserRole + 1;
constexpr int host_role = Qt::UserRole + 2;
constexpr int lane_role = Qt::UserRole + 3;
constexpr int active_role = Qt::UserRole + 4;
constexpr int current_role = Qt::UserRole + 5;

class Diagram final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void start()
    {
        m_points.clear();
        m_path.clear();
        m_other.clear();
        m_width = 42;
    }

    int place(int row, u64 id, u64 parent, u64 lane, bool active)
    {
        int x = 20 + 15 * static_cast<int>(min(lane, 4uLL));
        m_width = qMax(m_width, x + 20);
        QPointF dot(x, row * row_height + row_height / 2);
        if (auto it = m_points.constFind(parent); it != m_points.cend()) {
            auto& line = active ? m_path : m_other;
            line.moveTo(*it);
            line.cubicTo(*it + QPointF(0, 25), QPointF(x, it->y() + 10), QPointF(x, it->y() + 39));
            line.lineTo(dot);
        }
        m_points.insert(id, dot);
        return x;
    }

    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return { 280, row_height }; }

    void paint(QPainter* painter, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        painter->save();
        painter->setClipRect(option.rect);
        painter->setRenderHint(QPainter::Antialiasing);
        bool selected = option.state & QStyle::State_Selected;
        bool current = index.data(current_role).toBool();
        QColor accent(option.palette.base().color().lightness() > 128 ? "#b94923" : "#fc9060");
        auto text = option.palette.text().color();
        auto muted = text;
        muted.setAlpha(165);
        if (selected || (option.state & QStyle::State_MouseOver)) {
            auto tint = selected ? accent : text;
            tint.setAlpha(selected ? 28 : 13);
            painter->setPen(Qt::NoPen);
            painter->setBrush(tint);
            painter->drawRoundedRect(option.rect.adjusted(1, 2, -1, -2), 8, 8);
        }
        painter->translate(option.rect.topLeft() - QPoint(0, index.row() * row_height));
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(option.palette.mid(), 1.5));
        painter->drawPath(m_other);
        painter->setPen(QPen(accent, 2));
        painter->drawPath(m_path);
        painter->translate(0, index.row() * row_height);
        auto dot = QPointF(index.data(lane_role).toInt(), row_height / 2);
        painter->setPen(QPen(index.data(active_role).toBool() ? accent : muted, 1.8));
        painter->setBrush(current ? QBrush(accent) : option.palette.base());
        painter->drawEllipse(dot, 4, 4);
        if (current) {
            painter->setBrush(Qt::NoBrush);
            painter->drawEllipse(dot, 8, 8);
        }
        auto font = option.font;
        font.setPixelSize(14);
        font.setWeight(current ? QFont::DemiBold : QFont::Medium);
        painter->setFont(font);
        painter->setPen(text);
        auto available = option.rect.width() - m_width - 16;
        painter->drawText(m_width, 22, painter->fontMetrics().elidedText(index.data().toString(), Qt::ElideRight, available));
        font.setPixelSize(12);
        font.setWeight(QFont::Normal);
        painter->setFont(font);
        painter->setPen(current ? accent : muted);
        auto info = index.data(host_role).toString();
        if (current)
            info += "   ·   Here now";
        painter->drawText(m_width, 40, painter->fontMetrics().elidedText(info, Qt::ElideRight, available));
        painter->restore();
    }

private:
    QHash<u64, QPointF> m_points;
    QPainterPath m_path;
    QPainterPath m_other;
    int m_width { 42 };
};

// The Rust tree retains inactive branches. A step is usable only if the
// live snapshot still maps the visit key to the same web address.
bool go(Tab& tab, u64 id, u64 revision)
{
    if (!tab.is_loaded() || !regular_tab(tab.view()))
        return false;
    JsonObject selection;
    selection.set("tab"sv, *tab.session_tab_id());
    selection.set("revision"sv, revision);
    selection.set("id"sv, id);
    auto reply = Epoch::answer("trail:select"sv, move(selection));
    if (!reply.has_value() || !reply->is_object())
        return false;
    auto const& data = reply->as_object();
    auto url = data.get_string("url"sv);
    auto key = data.get_string("key"sv);
    if (!key.has_value() || !url.has_value())
        return false;
    auto target = URL::Parser::basic_parse(*url);
    if (!target.has_value() || !target->scheme().is_one_of("http"sv, "https"sv) || target->includes_credentials())
        return false;
    if (data.get_bool("current"sv).value_or(false))
        return tab.url().equals(*target, URL::ExcludeFragment::Yes);

    QPointer<Tab> guard(&tab);
    auto view_id = tab.view().view_id();
    auto snapshot = tab.view().session_history_snapshot();
    if (!guard || !guard->is_loaded() || guard->view().view_id() != view_id)
        return false;
    for (auto const& entry : snapshot.entries) {
        if (entry.navigation_api_key.to_utf8() == *key && entry.document_state.resource.has<Empty>()
            && entry.url.equals(*target, URL::ExcludeFragment::Yes) && snapshot.used_steps.contains_slow(entry.step)) {
            guard->view().traverse_the_history_to_step(entry.step);
            return true;
        }
    }
    guard->view().load_from_user_input(*target);
    return true;
}

}

void show_epoch_trail(Tab& tab)
{
    if (!tab.is_loaded())
        return;
    if (!regular_tab(tab.view())) {
        show_epoch_notice(tab.view(), "Tab trails are available in regular windows");
        return;
    }
    if (auto* existing = tab.findChild<QDialog*>("epochTrailDialog"); existing && existing->isVisible()) {
        existing->raise();
        return;
    }

    auto* dialog = new QDialog(&tab);
    dialog->setObjectName("epochTrailDialog");
    dialog->setWindowTitle("Tab trail");
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->resize(480, 530);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 20, 20, 16);
    layout->setSpacing(12);
    auto* top = new QHBoxLayout;
    auto* label = new QLabel("Tab trail", dialog);
    label->setStyleSheet("font-weight:600; font-size:21px");
    auto* counts = new QLabel(dialog);
    top->addWidget(label);
    top->addStretch();
    top->addWidget(counts);
    layout->addLayout(top);
    auto* filter = new QLineEdit(dialog);
    filter->setAccessibleName("Find in this tab's trail");
    filter->setPlaceholderText("Find a page or site");
    filter->setMaxLength(128);
    filter->setClearButtonEnabled(true);
    filter->setMinimumHeight(30);
    layout->addWidget(filter);
    auto* rows = new QListWidget(dialog);
    rows->setObjectName("epochTrailList");
    rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rows->setMouseTracking(true);
    rows->setUniformItemSizes(true);
    auto* diagram = new Diagram(rows);
    rows->setItemDelegate(diagram);
    layout->addWidget(rows, 1);
    auto* message = new QLabel(dialog);
    message->setTextFormat(Qt::PlainText);
    message->setMinimumWidth(1);
    message->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(message);
    auto* footer = new QHBoxLayout;
    auto* dismiss = new QPushButton("Close", dialog);
    auto* open = new QPushButton("Open page", dialog);
    open->setObjectName("epochVisitTrailPage");
    open->setDefault(true);
    footer->addWidget(dismiss);
    footer->addStretch();
    footer->addWidget(open);
    layout->addLayout(footer);

    auto fill = [dialog, rows, counts, diagram, open, message, &tab](QString const& text) {
        rows->clear();
        diagram->start();
        JsonObject query;
        query.set("tab"sv, tab.session_tab_id().value_or(0));
        query.set("filter"sv, ak_string_from_qstring(text));
        auto answer = Epoch::answer("trail:list"sv, move(query));
        open->setEnabled(false);
        if (!answer.has_value() || !answer->is_object())
            return;
        auto const& tree = answer->as_object();
        auto count = tree.get_integer<int>("count"sv).value_or(0);
        auto branches = tree.get_integer<int>("branches"sv).value_or(0);
        counts->setText(QString("%1 %2   ·   %3 %4").arg(count).arg(count == 1 ? "page" : "pages").arg(branches).arg(branches == 1 ? "path" : "paths"));
        dialog->setProperty("epochRevision", QVariant::fromValue<qulonglong>(tree.get_integer<u64>("revision"sv).value_or(0)));
        int selected = 0;
        if (auto list = tree.get_array("rows"sv); list.has_value()) {
            for (auto const& value : list->values()) {
                auto const& row = value.as_object();
                auto id = row.get_integer<u64>("id"sv).value_or(0);
                bool current = row.get_bool("current"sv).value_or(false);
                bool active = row.get_bool("active"sv).value_or(false);
                if (current)
                    selected = rows->count();
                auto filtered = !text.trimmed().isEmpty();
                auto x = diagram->place(rows->count(), id, filtered ? 0 : row.get_integer<u64>("parent"sv).value_or(0), filtered ? 0 : row.get_integer<u64>("lane"sv).value_or(0), active);
                auto address = qstring_from_ak_string(row.get_string("url"sv).value_or(String {}));
                auto* item = new QListWidgetItem(qstring_from_ak_string(row.get_string("title"sv).value_or(String {})), rows);
                item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(id));
                item->setData(address_role, address);
                item->setToolTip("<qt>" + address.toHtmlEscaped() + "</qt>");
                item->setData(active_role, active);
                item->setData(current_role, current);
                item->setData(lane_role, x);
                item->setData(host_role, qstring_from_ak_string(row.get_string("host"sv).value_or(String {})));
            }
        }
        if (!rows->count()) {
            message->setText(count ? "No matching pages" : "Browse a website to start a trail in this tab.");
            return;
        }
        rows->setCurrentRow(selected);
        rows->scrollToItem(rows->currentItem(), QAbstractItemView::PositionAtCenter);
    };
    QObject::connect(dismiss, &QPushButton::clicked, dialog, &QDialog::reject);
    QObject::connect(filter, &QLineEdit::textChanged, dialog, fill);
    QObject::connect(rows, &QListWidget::currentItemChanged, dialog, [open, message, dialog](QListWidgetItem* item) {
        if (!item)
            return;
        auto here = item->data(current_role).toBool();
        open->setText(here ? "Done" : "Open page");
        open->setEnabled(true);
        message->setText(message->fontMetrics().elidedText(item->data(address_role).toString(), Qt::ElideMiddle, dialog->width() - 40));
    });
    QObject::connect(rows, &QListWidget::itemActivated, open, [open] { open->click(); });
    QObject::connect(open, &QPushButton::clicked, dialog, [rows, dialog, &tab] {
        auto* item = rows->currentItem();
        if (!item)
            return;
        auto id = item->data(Qt::UserRole).toULongLong();
        auto revision = dialog->property("epochRevision").toULongLong();
        auto guard = QPointer<Tab>(&tab);
        dialog->accept();
        if (guard && !go(*guard, id, revision) && guard && guard->is_loaded())
            show_epoch_notice(guard->view(), "The tab changed. Open the trail again.");
    });
    fill({});
    dialog->open();
    rows->setFocus();
    if (rows->currentItem())
        rows->scrollToItem(rows->currentItem(), QAbstractItemView::PositionAtCenter);
}

void add_epoch_trail_action(QMenu& menu, Tab& tab)
{
    if (!tab.is_loaded() || !regular_tab(tab.view()))
        return;
    if (!menu.isEmpty())
        menu.addSeparator();
    auto* action = menu.addAction("Show Tab Trail…");
    action->setObjectName("epochOpenTrail");
}

}
