/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "Queue.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>

#include <QButtonGroup>
#include <QDateTimeEdit>
#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird::Snooze {

namespace {

class Dawn final : public QWidget {
public:
    Dawn() { setFixedSize(72, 52); }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath sky;
        sky.addRoundedRect(QRectF(rect()), 11, 11);
        QLinearGradient colors(0, 0, 0, height());
        colors.setColorAt(0, "#a2b7ce");
        colors.setColorAt(.55, "#ffd1a0");
        colors.setColorAt(1, "#e48665");
        p.fillPath(sky, colors);
        p.setClipPath(sky);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#fff5c8"));
        p.drawEllipse(QPointF(44, 26), 10, 10);
        QPainterPath land;
        land.moveTo(0, 22);
        land.cubicTo(32, 23, 26, 45, 75, 27);
        land.lineTo(75, 55);
        land.lineTo(0, 55);
        p.fillPath(land, QColor("#5b7083"));
        land = QPainterPath();
        land.moveTo(0, 45);
        land.cubicTo(32, 45, 50, 22, 75, 35);
        land.lineTo(75, 55);
        land.lineTo(0, 55);
        p.fillPath(land, QColor("#264351"));
        p.setPen(QPen(QColor("#264351"), 1.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(18, 13, 22, 15);
        p.drawLine(22, 15, 25, 12);
        p.drawLine(11, 17, 14, 18);
        p.drawLine(14, 18, 16, 16);
    }
};

QLabel* label(QString const& title, char const* role)
{
    auto* out = new QLabel(title);
    out->setTextFormat(Qt::PlainText);
    out->setObjectName(role);
    return out;
}

QPushButton* button(QString const& title, char const* id)
{
    auto* action = new QPushButton(title);
    action->setObjectName(id);
    action->setAutoDefault(false);
    action->setCursor(Qt::PointingHandCursor);
    return action;
}

QVBoxLayout* chrome(QDialog& dialog, QString const& title, QString const& subtitle)
{
    dialog.setWindowTitle(title);
    dialog.setAttribute(Qt::WA_DeleteOnClose);
    dialog.setWindowModality(Qt::WindowModal);
    auto c = Theme::panel();
    auto fg = Theme::is_dark() ? QStringLiteral("#10141a") : QStringLiteral("#ffffff");
    dialog.setStyleSheet(QStringLiteral(R"CSS(
        QDialog { background:%1; }
        QLabel { background:transparent; color:%2; font-size:13px; }
        QLabel#heading { font-size:21px; font-weight:650; letter-spacing:-.4px; }
        QLabel#detail, QLabel#hint { color:%3; font-size:12px; }
        QLabel#problem { color:%7; font-size:12px; }
        QListWidget { background:transparent; border:none; outline:none; }
        QPushButton, QDateTimeEdit { color:%2; font-size:13px; padding:7px 12px; min-height:18px; border-radius:8px; border:1px solid %5; background:%6; }
        QPushButton:hover { background:%9; }
        QPushButton:focus, QDateTimeEdit:focus { border-color:%4; }
        QPushButton[primary=true] { background:%4; color:%8; border-color:%4; font-weight:600; }
        QPushButton:disabled { color:%3; border-color:%5; background:%6; }
        QDateTimeEdit { selection-background-color:%4; selection-color:%8; }
    )CSS")
            .arg(c.surface.name(), c.text.name(), c.muted.name(), c.link.name(), c.edge.name(QColor::HexArgb), c.control.name(QColor::HexArgb), c.warning.name(), fg, c.pressed.name(QColor::HexArgb)));
    auto* column = new QVBoxLayout(&dialog);
    column->setContentsMargins(21, 21, 21, 21);
    column->setSpacing(13);
    auto* header = new QHBoxLayout;
    header->setSpacing(14);
    header->addWidget(new Dawn);
    auto* head = new QVBoxLayout;
    head->setSpacing(3);
    head->addWidget(label(title, "heading"));
    auto* detail = label({}, "detail");
    detail->setText(detail->fontMetrics().elidedText(subtitle, Qt::ElideRight, dialog.width() - 138));
    detail->setToolTip(subtitle.toHtmlEscaped());
    head->addWidget(detail);
    header->addLayout(head, 1);
    column->addLayout(header);
    return column;
}

class Choice final : public QAbstractButton {
public:
    Choice(QString name, QString time)
        : m_name(AK::move(name))
        , m_time(AK::move(time))
    {
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(43);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setText(m_name + " " + m_time);
    }
    QSize sizeHint() const override { return { 360, 43 }; }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        auto const& c = Theme::panel();
        p.setPen(hasFocus() ? QPen(c.link) : QPen(Qt::NoPen));
        p.setBrush(isChecked() ? c.pressed : underMouse() ? c.control
                                                          : Qt::transparent);
        p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 9, 9);
        p.setPen(QPen(isChecked() ? c.link : c.muted, 1.3));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(19, 21.5), 7, 7);
        if (isChecked()) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.link);
            p.drawEllipse(QPointF(19, 21.5), 4, 4);
        }
        auto f = font();
        f.setPixelSize(13);
        f.setWeight(isChecked() ? QFont::DemiBold : QFont::Medium);
        p.setFont(f);
        p.setPen(c.text);
        p.drawText(QRect(37, 0, 170, height()), Qt::AlignVCenter | Qt::AlignLeft, m_name);
        f.setWeight(QFont::Normal);
        p.setFont(f);
        p.setPen(c.muted);
        p.drawText(QRect(210, 0, width() - 224, height()), Qt::AlignVCenter | Qt::AlignRight, m_time);
    }
    QString m_name;
    QString m_time;
};

class Picker final : public QDialog {
public:
    Picker(BrowserWindow& window, Tab* tab, JsonObject const& data, JsonObject entry = {})
        : QDialog(&window)
        , m_window(window)
        , m_tab(tab)
        , m_original(AK::move(entry))
        , m_editing(!tab)
    {
        setObjectName("epochSnooze");
        setFixedWidth(438);
        auto page = tab ? tab->title() : text(m_original, "title"sv);
        if (page.isEmpty())
            page = tab ? qstring_from_ak_string(tab->url().serialized_host()) : text(m_original, "site"sv);
        auto* column = chrome(*this, tab ? "Snooze this tab" : "Change return time", page.left(300).simplified());
        auto* rows = new QVBoxLayout;
        rows->setSpacing(2);
        auto* group = new QButtonGroup(this);
        for (auto const& value : data.get_array("choices"sv)->values()) {
            auto const& item = value.as_object();
            auto* row = new Choice(text(item, "label"sv), text(item, "when"sv));
            row->setProperty("at", QVariant::fromValue<qlonglong>(item.get_integer<i64>("at"sv).value()));
            row->setObjectName(QStringLiteral("epochSnoozeOption%1").arg(group->buttons().size()));
            group->addButton(row);
            rows->addWidget(row);
        }
        auto* custom = new Choice("Choose a date", "Local time");
        custom->setObjectName("epochSnoozeCustom");
        group->addButton(custom);
        rows->addWidget(custom);
        column->addLayout(rows);

        auto* edit = new QDateTimeEdit(this);
        edit->setObjectName("epochSnoozeDate");
        edit->setAccessibleName("Return date and local time");
        edit->setCalendarPopup(true);
        edit->setDisplayFormat("ddd, dd MMM yyyy  ·  HH:mm");
        edit->setDateTime(QDateTime::fromString(text(data, "custom"sv), "yyyy-MM-dd HH:mm"));
        edit->hide();
        column->addWidget(edit);
        connect(custom, &Choice::toggled, this, [this, edit](bool selected) {
            edit->setVisible(selected);
            if (selected)
                edit->setFocus();
            fit();
        });
        auto* info = label(tab ? "This tab closes now. Its title and link are saved locally. The page loads when you select the returned tab." : "The page will return in the background. It will only load when you select it.", "hint");
        info->setWordWrap(true);
        info->setMinimumHeight(38);
        column->addWidget(info);
        auto clear_problem = [this, info, message = info->text()] {
            if (info->objectName() != "problem")
                return;
            info->setObjectName("hint");
            info->setStyleSheet({});
            info->setText(message);
            fit();
        };
        connect(edit, &QDateTimeEdit::dateTimeChanged, this, clear_problem);
        connect(group, &QButtonGroup::buttonClicked, this, clear_problem);
        auto* footer = new QHBoxLayout;
        auto* all = button("Snoozed tabs", "epochSnoozedList");
        all->setVisible(tab != nullptr);
        footer->addWidget(all);
        footer->addStretch();
        auto* cancel = button("Cancel", "epochSnoozeCancel");
        footer->addWidget(cancel);
        auto* save = button(tab ? "Snooze tab" : "Save time", "epochSnoozeSave");
        save->setProperty("primary", true);
        save->setDefault(true);
        footer->addWidget(save);
        column->addLayout(footer);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(all, &QPushButton::clicked, this, [this] {
            reject();
            manage(m_window);
        });
        connect(save, &QPushButton::clicked, this, [this, group, edit, custom, info] {
            auto* choice = group->checkedButton();
            if (!available(m_window) || !choice)
                return reject();
            auto plan = m_original;
            if (choice == custom) {
                edit->interpretText();
                plan.set("custom"sv, ak_string_from_qstring(edit->dateTime().toString("yyyy-MM-dd HH:mm")));
            } else {
                plan.set("at"sv, static_cast<i64>(choice->property("at").toLongLong()));
            }
            if (m_editing) {
                auto result = request("snooze:change"sv, plan);
                if (result.get_bool("ok"sv) != true)
                    return problem(*info, text(result, "error"sv));
                schedule();
                accept();
                return;
            }
            if (!m_tab || m_tab->window() != &m_window || !can_snooze(*m_tab))
                return problem(*info, "The tab changed or is no longer available.");
            auto review = request("snooze:time"sv, plan);
            if (review.get_bool("ok"sv) != true)
                return problem(*info, text(review, "error"sv));
            // Before-unload confirmation belongs to the source tab. No Qt
            // modal sheet should sit above it while the page is consulted.
            accept();
            if (m_tab)
                close_later(*m_tab, AK::move(plan));
        });
        if (tab) {
            connect(tab, &QObject::destroyed, this, &QDialog::reject);
            connect(tab, &Tab::url_changed, this, &QDialog::reject);
            connect(tab, &Tab::loading_changed, this, &QDialog::reject);
        }
        auto* initial = group->buttons().first();
        if (m_editing) {
            edit->setDateTime(QDateTime::fromMSecsSinceEpoch(m_original.get_integer<i64>("at"sv).value()));
            initial = custom;
        }
        initial->setChecked(true);
        if (tab)
            initial->setFocus();
        fit();
    }

private:
    void problem(QLabel& info, QString const& message)
    {
        info.setObjectName("problem");
        info.setStyleSheet(QString("color:%1").arg(Theme::panel().warning.name()));
        info.setText(message.isEmpty() ? "This reminder could not be saved." : message);
        fit();
    }
    void fit()
    {
        ensurePolished();
        layout()->activate();
        setFixedHeight(qMax(layout()->totalMinimumSize().height(), layout()->totalHeightForWidth(width())));
    }
    BrowserWindow& m_window;
    QPointer<Tab> m_tab;
    JsonObject m_original;
    bool m_editing;
};

class Rows final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return { 360, 62 }; }
    void paint(QPainter* p, QStyleOptionViewItem const& option, QModelIndex const& index) const override
    {
        p->save();
        auto const& c = Theme::panel();
        p->setRenderHint(QPainter::Antialiasing);
        bool selected = option.state & QStyle::State_Selected;
        auto r = option.rect.adjusted(0, 1, -1, -1);
        p->setPen(Qt::NoPen);
        p->setBrush(selected ? c.pressed : (option.state & QStyle::State_MouseOver) ? c.control
                                                                                    : Qt::transparent);
        p->drawRoundedRect(r, 8, 8);
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(selected ? c.link : c.muted, 1.5, Qt::SolidLine, Qt::RoundCap));
        auto center = r.topLeft() + QPoint(25, 30);
        p->drawEllipse(center, 9, 9);
        p->drawLine(center - QPoint(0, 5), center);
        p->drawLine(center, center + QPoint(4, 2));
        auto draw = [&](QString const& value, QRect box, QColor color, bool title = false, bool right = false) {
            auto f = option.font;
            f.setPixelSize(title ? 14 : 12);
            f.setWeight(title ? QFont::DemiBold : QFont::Normal);
            p->setFont(f);
            p->setPen(color);
            p->drawText(box, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft), p->fontMetrics().elidedText(value, Qt::ElideRight, box.width()));
        };
        draw(index.data().toString(), r.adjusted(46, 8, -14, -30), c.text, true);
        draw(index.data(Qt::UserRole).toString(), r.adjusted(46, 30, -180, -7), c.muted);
        draw(index.data(Qt::UserRole + 1).toString(), r.adjusted(r.width() - 180, 30, -14, -7), selected ? c.link : c.muted, false, true);
        p->restore();
    }
};

class Manager final : public QDialog {
public:
    explicit Manager(BrowserWindow& window)
        : QDialog(&window)
        , m_window(window)
    {
        setObjectName("epochSnoozed");
        setFixedWidth(506);
        auto* column = chrome(*this, "Snoozed tabs", "Times are shown in your current time zone.");
        m_list = new QListWidget(this);
        m_list->setObjectName("epochSnoozedRows");
        m_list->setAccessibleName("Scheduled tabs");
        m_list->setItemDelegate(new Rows(m_list));
        m_list->setMouseTracking(true);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        column->addWidget(m_list);
        m_hint = label({}, "hint");
        m_hint->setWordWrap(true);
        m_hint->setMinimumHeight(38);
        column->addWidget(m_hint);
        auto* footer = new QHBoxLayout;
        m_remove = button("Remove", "epochRemoveSnooze");
        m_change = button("Change time", "epochChangeSnooze");
        m_now = button("Open now", "epochOpenSnooze");
        m_now->setProperty("primary", true);
        auto* close = button("Done", "epochDoneSnooze");
        footer->addWidget(m_remove);
        footer->addWidget(m_change);
        footer->addStretch();
        footer->addWidget(close);
        footer->addWidget(m_now);
        column->addLayout(footer);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_list, &QListWidget::currentRowChanged, this, [this] { selection_changed(); });
        connect(m_list, &QListWidget::itemActivated, this, [this] { restore_now(); });
        connect(m_now, &QPushButton::clicked, this, [this] { restore_now(); });
        connect(m_change, &QPushButton::clicked, this, [this] {
            auto* item = selected();
            if (!item || !available(m_window))
                return;
            auto choices = request("snooze:choices"sv);
            if (!choices.has("choices"sv))
                return;
            auto* edit = new Picker(m_window, nullptr, choices, *item);
            connect(edit, &QDialog::finished, this, [this] {show();refresh(); });
            hide();
            edit->show();
        });
        connect(m_remove, &QPushButton::clicked, this, [this] {
            auto* item = selected();
            if (!item || !available(m_window))
                return;
            if (!m_confirm) {
                m_confirm = true;
                m_remove->setText("Remove reminder");
                m_hint->setText("This link will leave the list and the tab won’t return. Press Remove reminder to confirm.");
                return;
            }
            auto reply = request("snooze:remove"sv, *item);
            refresh();
            if (reply.get_bool("ok"sv) != true)
                m_hint->setText(text(reply, "error"sv));
            schedule();
        });
        refresh();
    }

private:
    void restore_now()
    {
        auto* item = selected();
        if (item && open_now(m_window, *item))
            return accept();
        refresh();
        m_hint->setText("The reminder changed or the tab could not be opened.");
    }
    JsonObject const* selected() const
    {
        int index = m_list->currentRow();
        if (index < 0 || static_cast<size_t>(index) >= m_rows.size())
            return nullptr;
        return &m_rows.at(index).as_object();
    }
    void selection_changed()
    {
        m_confirm = false;
        m_remove->setText("Remove");
        for (auto* action : { m_change, m_remove, m_now })
            action->setEnabled(selected() != nullptr);
        m_hint->setText(m_rows.is_empty() ? "No tabs are waiting. Right-click a web tab and choose Snooze tab to bring it back later." : "Tabs return in the background. Opening one now will load the page and clear its reminder.");
    }
    void refresh()
    {
        auto reply = request("snooze:list"sv);
        auto items = reply.get_array("items"sv);
        auto index = m_list->currentRow();
        m_list->clear();
        m_rows = items.has_value() ? *items : JsonArray {};
        for (auto const& value : m_rows.values()) {
            auto const& item = value.as_object();
            auto title = text(item, "title"sv);
            auto site = text(item, "site"sv);
            auto when = text(item, "when"sv);
            auto* row = new QListWidgetItem(title.isEmpty() ? site : title, m_list);
            row->setData(Qt::UserRole, site);
            row->setData(Qt::UserRole + 1, when);
            row->setData(Qt::AccessibleTextRole, row->text() + ", " + site + ", " + when);
        }
        m_list->setVisible(!m_rows.is_empty());
        m_list->setFixedHeight(qBound(1, m_list->count(), 6) * 62);
        if (m_list->count())
            m_list->setCurrentRow(qBound(0, index, m_list->count() - 1));
        selection_changed();
        if (!items.has_value())
            m_hint->setText(text(reply, "error"sv));
        ensurePolished();
        layout()->activate();
        setFixedHeight(qMax(layout()->totalMinimumSize().height(), layout()->totalHeightForWidth(width())));
    }
    BrowserWindow& m_window;
    JsonArray m_rows;
    QListWidget* m_list { nullptr };
    QLabel* m_hint { nullptr };
    QPushButton* m_remove { nullptr };
    QPushButton* m_change { nullptr };
    QPushButton* m_now { nullptr };
    bool m_confirm { false };
};

}

void manage(BrowserWindow& window)
{
    if (!available(window))
        return;
    if (auto* existing = window.findChild<QDialog*>("epochSnoozed")) {
        if (existing->isVisible())
            existing->raise();
        return;
    }
    (new Manager(window))->show();
}

void pick(Tab& tab)
{
    auto* window = qobject_cast<BrowserWindow*>(tab.window());
    if (!window || !available(*window))
        return;
    if (!can_snooze(tab))
        return show_epoch_notice(window->view(), "Choose an unpinned web tab outside a split.");
    auto data = request("snooze:choices"sv);
    if (data.get_bool("ok"sv) != true)
        return;
    (new Picker(*window, &tab, data))->show();
}

void add_action(QMenu& menu, Tab& tab)
{
    auto* action = menu.addAction("Snooze tab…");
    action->setObjectName("epochSnoozeAction");
    QObject::connect(&menu, &QMenu::aboutToShow, &tab, [action, &tab] {
        auto* window = qobject_cast<BrowserWindow*>(tab.window());
        action->setVisible(window && available(*window));
        action->setEnabled(can_snooze(tab));
    });
    QObject::connect(action, &QAction::triggered, &tab, [&tab] { pick(tab); });
}

}
