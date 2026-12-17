/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Choice.h>
#include <Epoch/Epoch.h>
#include <Epoch/Performance/Gauges.h>
#include <Epoch/Performance/Performance.h>
#include <Epoch/TabSleep.h>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>

namespace Ladybird::Performance {
namespace {

class Panel final : public QDialog {
public:
    explicit Panel(BrowserWindow& window)
        : QDialog(&window)
        , m_owner(&window)
    {
        setObjectName("epochPerformance");
        if (window.testAttribute(Qt::WA_DontShowOnScreen))
            setAttribute(Qt::WA_DontShowOnScreen);
        setWindowTitle("Performance");
        setAttribute(Qt::WA_DeleteOnClose);
        setFixedWidth(670);
        auto colors = Theme::panel();
        auto foreground = Theme::is_dark() ? QColor(20, 23, 30) : QColor(255, 255, 255);
        setStyleSheet(QStringLiteral(R"CSS(
            QDialog { background:%1; }
            QLabel { color:%2; background:transparent; font-size:13px; font-weight:550; }
            QLabel#heading { font-size:24px; font-weight:620; letter-spacing:-.4px; }
            QLabel#quiet, QLabel#epochSummary, QLabel#epochPerformanceStatus { color:%3; font-size:12px; font-weight:420; }
            QComboBox,QPushButton { color:%2; padding:7px 10px; border:1px solid %5; border-radius:8px; background:%6; min-height:18px; font-size:13px; }
            QComboBox::drop-down { width:26px; border:none; }
            QComboBox::down-arrow { image:none; }
            QComboBox QAbstractItemView { color:%2; background:%1; selection-color:%7; selection-background-color:%4; }
            QComboBox:focus,QPushButton:focus { border-color:%4; }
            QComboBox:hover,QPushButton:hover { background:%8; }
            QPushButton#epochPerformanceApply { color:%7; background:%4; border-color:%4; font-weight:600; padding:7px 16px; }
            QPushButton#epochPerformanceApply:disabled { background:%6; color:%3; border-color:%5; }
        )CSS")
                .arg(colors.surface.name(), colors.text.name(), colors.muted.name(), colors.link.name(), colors.edge.name(QColor::HexArgb), colors.control.name(QColor::HexArgb), foreground.name(), colors.pressed.name(QColor::HexArgb)));
        auto* body = new QVBoxLayout(this);
        body->setContentsMargins(23, 20, 23, 21);
        body->setSpacing(0);
        auto* heading = new QHBoxLayout;
        heading->addWidget(label("Performance", "heading"));
        heading->addStretch();
        m_summary = label({}, "epochSummary");
        heading->addWidget(m_summary);
        body->addLayout(heading);
        body->addSpacing(13);
        m_gauges = new Gauges(this);
        body->addWidget(m_gauges);
        auto row = [&](QString title, QString detail, QString id) {
            auto* layout = new QHBoxLayout;
            layout->setSpacing(14);
            auto* copy = new QVBoxLayout;
            copy->setSpacing(3);
            auto* caption = label(title);
            copy->addWidget(caption);
            copy->addWidget(label(detail, "quiet"));
            layout->addLayout(copy, 1);
            auto* combo = new EpochChoice(this);
            combo->setFixedWidth(156);
            combo->setAccessibleName(title);
            caption->setBuddy(combo);
            combo->setObjectName(id);
            layout->addWidget(combo);
            body->addLayout(layout);
            return combo;
        };
        m_idle = row("Sleep inactive tabs", "Use the browser’s idle timer for eligible background tabs.", "epochIdleMinutes");
        body->addSpacing(15);
        m_goal = row("Soft memory target", "After a minute over target, sleep one eligible tab at a time.", "epochMemoryTarget");
        body->addSpacing(15);
        m_status = label("Memory and CPU include private windows. Tab counts include only regular windows.", "epochPerformanceStatus");
        m_status->setWordWrap(true);
        m_status->setMinimumHeight(30);
        m_status->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        body->addWidget(m_status);
        body->addSpacing(11);
        auto* actions = new QHBoxLayout;
        actions->setSpacing(9);
        auto button = [&](QString name, QString id) {
            auto* result = new QPushButton(name, this);
            result->setObjectName(id);
            result->setAutoDefault(false);
            result->setCursor(Qt::PointingHandCursor);
            actions->addWidget(result);
            return result;
        };
        auto* review = button("Review tabs…", "epochPerformanceReview");
        auto* tasks = button("Task manager", "epochPerformanceTasks");
        actions->addStretch();
        auto* close = button("Done", "epochPerformanceDone");
        m_apply = button("Apply", "epochPerformanceApply");
        m_apply->setEnabled(false);
        body->addLayout(actions);
        connect(close, &QPushButton::clicked, this, &QDialog::reject);
        connect(tasks, &QPushButton::clicked, this, [] { Application::the().show_process_manager(); });
        connect(review, &QPushButton::clicked, this, [this] {
            auto owner = m_owner;
            reject();
            if (owner)
                show_epoch_sleep_review(*owner, false);
        });
        auto settings = configuration();
        if (settings.get_bool("ok"sv) == true) {
            auto fill = [&](EpochChoice* choice, StringView list, StringView value) {
                if (auto rows = settings.get_array(list); rows.has_value()) {
                    for (auto const& item : rows->values()) {
                        auto const& option = item.as_object();
                        choice->addItem(text(option, "label"sv), option.get_u32("value"sv).value_or(0));
                    }
                }
                choice->setCurrentIndex(choice->findData(settings.get_u32(value).value_or(0)));
                connect(choice, &QComboBox::currentIndexChanged, this, &Panel::edited);
            };
            fill(m_idle, "intervals"sv, "idle"sv);
            fill(m_goal, "goals"sv, "goal"sv);
            remember(settings);
        } else {
            m_goal->setEnabled(false);
            m_idle->setEnabled(false);
            m_status->setText("Couldn’t open this profile’s performance settings.");
        }
        connect(m_apply, &QPushButton::clicked, this, [this] {
            auto saved = apply(m_revision, m_prior_idle, m_idle->currentData().toUInt(), m_goal->currentData().toUInt());
            if (saved.get_bool("ok"sv) != true) {
                m_status->setText(text(saved, "message"sv));
                return;
            }
            remember(saved);
            m_status->setText(m_prior_goal ? "Saved. The target is a guide. Active pages and media may keep usage above it." : "Saved. The soft memory target is off.");
            refresh();
        });
        m_poll.setObjectName("epochPerformanceReadings");
        m_poll.setParent(this);
        m_poll.setInterval(2000);
        connect(&m_poll, &QTimer::timeout, this, &Panel::refresh);
        adjustSize();
        setFixedHeight(sizeHint().height());
    }

private:
    QLabel* label(QString name, QString style = {})
    {
        auto* item = new QLabel(name, this);
        item->setObjectName(style);
        item->setTextFormat(Qt::PlainText);
        return item;
    }

    void remember(JsonObject const& data)
    {
        m_revision = data.get_integer<u64>("revision"sv).value_or(0);
        m_prior_goal = data.get_u32("goal"sv).value_or(0);
        m_prior_idle = data.get_u32("idle"sv).value_or(0);
        m_apply->setEnabled(false);
    }

    void edited()
    {
        bool changed = m_prior_goal != m_goal->currentData().toUInt() || m_prior_idle != m_idle->currentData().toUInt();
        m_apply->setEnabled(changed);
        m_status->setText(changed ? "Sleeping reloads a page on return and can lose in-page state. Active tabs, pins and edited forms stay awake." : "Memory and CPU include private windows. Tab counts include only regular windows.");
    }

    void showEvent(QShowEvent* event) override
    {
        QDialog::showEvent(event);
        refresh();
        m_poll.start();
    }

    void hideEvent(QHideEvent* event) override
    {
        m_poll.stop();
        (void)Epoch::answer("performance:close"sv);
        QDialog::hideEvent(event);
    }

    void refresh()
    {
        if (!isVisible() || isMinimized() || !m_owner)
            return;
        auto frame = sample();
        if (frame.get_bool("ok"sv) != true) {
            m_summary->setText("Waiting for readings");
            return;
        }
        m_summary->setText(QStringLiteral("%1 loaded   ·   %2 asleep   ·   %3 processes")
                .arg(frame.get_u32("loaded"sv).value_or(0))
                .arg(frame.get_u32("asleep"sv).value_or(0))
                .arg(frame.get_u32("count"sv).value_or(0)));
        m_gauges->update_reading(AK::move(frame));
    }

    QPointer<BrowserWindow> m_owner;
    Gauges* m_gauges;
    QLabel* m_summary;
    QLabel* m_status;
    EpochChoice* m_idle;
    EpochChoice* m_goal;
    QPushButton* m_apply;
    QTimer m_poll;
    u64 m_revision { 0 };
    u32 m_prior_goal { 0 };
    u32 m_prior_idle { 0 };
};

QPointer<Panel> s_panel;

}

void show(BrowserWindow& window)
{
    if (window.is_private() != WebView::IsPrivate::No)
        return;
    if (s_panel && (!s_panel->isVisible() || s_panel->parentWidget() != &window)) {
        s_panel->close();
        s_panel.clear();
    }
    if (!s_panel)
        s_panel = new Panel(window);
    s_panel->showNormal();
    s_panel->raise();
    s_panel->activateWindow();
}

}
