/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "Desk.h"
#include "Art.h"
#include "Driver.h"
#include "Link.h"
#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Presentation.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Theme.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WindowToolbar.h>

#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace Ladybird::Ghost {

static QString field(JsonObject const& object, StringView name)
{
    return qstring_from_ak_string(object.get_string(name).value_or(String {}));
}

static QLabel* label(QString const& text, QString const& role = {})
{
    auto* widget = new QLabel;
    widget->setTextFormat(Qt::PlainText);
    widget->setText(text);
    widget->setProperty("role", role);
    widget->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return widget;
}

static QLabel* explanation(QString const& text)
{
    auto* widget = label(text, "small");
    widget->setWordWrap(true);
    return widget;
}

static QPushButton* button(QString const& name, QString const& text, bool primary = false)
{
    auto* widget = new QPushButton(text);
    widget->setObjectName("epochTask" + name);
    widget->setAutoDefault(false);
    widget->setCursor(Qt::PointingHandCursor);
    widget->setProperty("primary", primary);
    return widget;
}

static QPlainTextEdit* text_box(QString const& name, bool editable = false)
{
    auto* area = new QPlainTextEdit;
    area->setObjectName("epochTask" + name);
    area->setReadOnly(!editable);
    area->setTabChangesFocus(true);
    area->setMinimumSize(40, 56);
    area->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    area->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return area;
}

class Indicator final : public QToolButton {
public:
    explicit Indicator(WindowToolbar& toolbar)
        : QToolButton(&toolbar)
    {
        setObjectName("epochTaskIndicator");
        setFixedSize(28, 28);
        setCursor(Qt::PointingHandCursor);
        setAccessibleName("Show Ghost tab");
        toolbar.add_epoch_task_button(*this);
    }
    void set_state(QString const& text, bool running)
    {
        m_running = running;
        setToolTip("Show Ghost tab · " + text);
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        auto const& colors = Theme::panel();
        p.setRenderHint(QPainter::Antialiasing);
        if (underMouse() || hasFocus()) {
            p.setPen(Qt::NoPen);
            p.setBrush(colors.pressed);
            p.drawRoundedRect(rect(), 7, 7);
        }
        paint_companion(p, QRectF(2, 2, 23, 23), colors.text, colors.surface);
        p.setPen(QPen(colors.surface, 1.5));
        p.setBrush(m_running ? QColor(60, 186, 128) : QColor(230, 129, 70));
        p.drawEllipse(QPointF(21, 21), 4.5, 4.5);
    }
    bool m_running { false };
};

static void apply_appearance(QDialog& desk)
{
    auto const& colors = Theme::panel();
    auto accent = Theme::is_dark() ? "#f8bc92" : "#254e51";
    auto foreground = Theme::is_dark() ? "#302323" : "#ffffff";
    desk.setStyleSheet(QStringLiteral(R"CSS(
        QDialog#epochGhostDesk, QWidget#epochTaskPanel, QWidget#epochTaskHeader { background:%1; }
        QWidget#epochTaskHeader { border-bottom:1px solid %5; }
        QWidget#epochTaskPanel { border-left:1px solid %5; }
        QLabel { color:%2; background:transparent; font-size:13px; }
        QLabel[role=brand] { font-size:17px; font-weight:650; letter-spacing:-0.55px; }
        QLabel[role=title] { font-size:24px; font-weight:650; letter-spacing:-0.65px; }
        QLabel[role=field] { font-size:13px; font-weight:600; }
        QLabel[role=small] { color:%3; font-size:12px; }
        QLabel[role=stage] { color:%4; font-weight:650; font-size:11px; letter-spacing:1.15px; }
        QLabel[role=warning] { color:%8; font-size:12px; }
        QLabel#epochTaskAddress { color:%3; font-size:12px; padding:9px 16px; background:%1; border-bottom:1px solid %5; }
        QPushButton { color:%2; padding:6px 12px; border:1px solid %5; border-radius:8px; background:%6; min-height:18px; font-size:13px; }
        QPushButton:hover { background:%7; }
        QPushButton:disabled { color:%3; background:transparent; border-color:%5; }
        QPushButton[primary=true] { color:%9; background:%4; border-color:%4; font-weight:600; padding:9px 14px; }
        QPushButton[primary=true]:disabled { background:%6; color:%3; border-color:%5; }
        QPushButton#epochTaskHide { color:%3; background:transparent; border-color:transparent; }
        QPushButton#epochTaskHide:hover { background:%7; }
        QLineEdit, QPlainTextEdit, QListWidget { background:%10; padding:8px; color:%2; font-size:13px; border-radius:9px; border:1px solid %5; selection-color:%9; selection-background-color:%4; }
        QLineEdit { padding:9px 10px; }
        QPlainTextEdit { padding:8px 7px; }
        QTextEdit#epochLinkPreview { padding:10px; background:%10; border:1px solid %5; border-radius:9px; }
        QListWidget { padding:4px; outline:0; }
        QListWidget::item { padding:8px 7px; border-radius:6px; }
        QListWidget::item:hover { background:%7; }
        QListWidget::item:selected { background:%4; color:%9; }
        QLineEdit:focus,QPlainTextEdit:focus,QPushButton:focus,QListWidget:focus { border-color:%4; }
        QTabBar { background:transparent; }
        QTabBar::tab { background:transparent; color:%3; padding:8px 6px; font-size:12px; border-bottom:2px solid %5; }
        QTabBar::tab:selected { color:%4; font-weight:600; border-bottom:2px solid %4; }
    )CSS")
            .arg(colors.surface.name(), colors.text.name(), colors.muted.name(), accent,
                colors.edge.name(QColor::HexArgb), colors.control.name(QColor::HexArgb), colors.pressed.name(QColor::HexArgb),
                colors.warning.name(), foreground, colors.page.name()));
}

class Desk final : public QDialog {
public:
    Desk(BrowserWindow& window, StringView input)
        : QDialog(&window)
        , m_window(window)
    {
        setObjectName("epochGhostDesk");
        setWindowTitle("Ghost tabs");
        setAttribute(Qt::WA_DeleteOnClose);
        setMinimumSize(670, 560);
        resize(qBound(760, window.width() - 34, 1170), qBound(610, window.height() - 30, 798));
        apply_appearance(*this);
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(0);
        auto* header = new QWidget;
        header->setObjectName("epochTaskHeader");
        auto* top = new QHBoxLayout(header);
        top->setContentsMargins(18, 11, 16, 11);
        top->setSpacing(10);
        auto* symbol = new QLabel;
        auto dpr = devicePixelRatioF();
        QPixmap mark(qRound(26 * dpr), qRound(26 * dpr));
        mark.setDevicePixelRatio(dpr);
        mark.fill(Qt::transparent);
        {
            QPainter p(&mark);
            paint_companion(p, QRectF(0, 0, 26, 26), Theme::panel().text, Theme::panel().surface);
        }
        symbol->setPixmap(mark);
        top->addWidget(symbol);
        auto* name = label("Ghost tabs", "brand");
        name->setObjectName("epochTaskBrand");
        name->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
        top->addWidget(name);
        m_state = label({}, "small");
        m_state->setObjectName("epochTaskState");
        top->addWidget(m_state, 1);
        auto* hide_button = button("Hide", "Hide");
        hide_button->setToolTip("Keep this task in the toolbar");
        m_end = button("End", "End task");
        m_end->setToolTip("Close this temporary page and discard its findings");
        top->addWidget(hide_button);
        top->addWidget(m_end);
        all->addWidget(header);
        auto* body = new QHBoxLayout;
        body->setSpacing(0);
        all->addLayout(body, 1);
        m_stage = new QStackedWidget;
        m_stage->addWidget(new Crossing(*this));
        auto* live = new QWidget;
        auto* live_column = new QVBoxLayout(live);
        live_column->setContentsMargins(0, 0, 0, 0);
        live_column->setSpacing(0);
        m_address = label({});
        m_address->setObjectName("epochTaskAddress");
        m_address->setLayoutDirection(Qt::LeftToRight);
        live_column->addWidget(m_address);
        auto* surface = new QWidget;
        (new QVBoxLayout(surface))->setContentsMargins(0, 0, 0, 0);
        live_column->addWidget(surface, 1);
        m_stage->addWidget(live);
        body->addWidget(m_stage, 1);
        m_driver = new Driver(window, *surface, *this);
        m_panel = new QWidget;
        m_panel->setObjectName("epochTaskPanel");
        m_panel->setFixedWidth(376);
        body->addWidget(m_panel);
        auto* right = new QVBoxLayout(m_panel);
        right->setContentsMargins(23, 22, 23, 20);
        right->setSpacing(10);
        m_kicker = label({}, "stage");
        m_heading = label({}, "title");
        m_hint = explanation({});
        m_hint->setMaximumHeight(70);
        right->addWidget(m_kicker);
        right->addWidget(m_heading);
        right->addWidget(m_hint);
        m_error = label({}, "warning");
        m_error->setWordWrap(true);
        right->addWidget(m_error);
        m_pages = new QStackedWidget;
        right->addWidget(m_pages, 1);
        build_draft();
        build_review();
        build_task();
        m_indicator = new Indicator(window.toolbar());
        connect(m_indicator, &QToolButton::clicked, this, [this] { open_task(); });
        connect(hide_button, &QPushButton::clicked, this, &Desk::tuck_away);
        connect(m_end, &QPushButton::clicked, this, [this] {
            if (m_link && m_link->active())
                return m_link->stop();
            if (m_driver->phase() == "draft"sv)
                close();
            else
                m_driver->stop();
        });
        m_driver->on_change = [this] {
            if (m_link)
                m_link->driver_changed();
            update_desk();
        };
        if (auto draft = m_driver->draft(input); draft.has_value()) {
            m_topic->setText(field(*draft, "goal"sv));
            m_sites->setPlainText(field(*draft, "url"sv));
        }
        update_desk();
        m_topic->setFocus();
    }

    ~Desk() override
    {
        m_driver->on_change = nullptr;
        if (m_link) {
            m_link->on_change = nullptr;
            m_link->stop();
        }
        m_driver->stop();
        delete m_indicator.data();
    }

    void open_task()
    {
        if (epoch_presenting(m_window))
            return;
        showNormal();
        raise();
        activateWindow();
    }

    bool interrupt(bool take_over)
    {
        if (m_link && m_link->active())
            m_link->stop();
        if (!m_driver->view())
            return false;
        if (take_over)
            open_task();
        return m_driver->change(take_over ? "take"sv : "pause"sv);
    }

    void connect_tool()
    {
        if (m_link && m_link->active())
            return;
        if (m_driver->phase() != "draft"sv || !m_topic->text().isEmpty() || !m_sites->toPlainText().isEmpty()) {
            m_error->setText("Use an empty Ghost tab to connect a tool.");
            m_error->show();
            return;
        }
        if (!m_link) {
            m_link = new Link(*m_driver, *m_pages);
            m_pages->addWidget(m_link);
            m_link->on_change = [this] {
                update_desk();
                if (!m_link->active() && !m_link->notice().isEmpty()) {
                    m_error->setText(m_link->notice());
                    m_error->show();
                }
            };
        }
        m_link->setup();
    }

    void tuck_away()
    {
        if (m_driver->phase() == "owner"sv)
            interrupt(false);
        hide();
    }

private:
    void done(int result) override
    {
        setObjectName({});
        m_driver->on_change = nullptr;
        if (m_link) {
            m_link->on_change = nullptr;
            m_link->stop();
        }
        m_driver->stop();
        if (m_indicator)
            m_indicator->hide();
        QDialog::done(result);
    }

    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Escape)
            return tuck_away();
        QDialog::keyPressEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QDialog::resizeEvent(event);
        if (m_panel)
            m_panel->setFixedWidth(qBound(335, width() * 36 / 100, 397));
        update_address();
    }

    void update_address()
    {
        if (!m_driver || !m_driver->view())
            return;
        auto url = qstring_from_ak_string(m_driver->view()->url().serialize());
        m_address->setText(m_address->fontMetrics().elidedText(url, Qt::ElideMiddle, qMax(0, m_address->width() - 33)));
        m_address->setToolTip(url.toHtmlEscaped());
    }

    QVBoxLayout* page()
    {
        auto* content = new QWidget;
        m_pages->addWidget(content);
        auto* column = new QVBoxLayout(content);
        column->setContentsMargins(0, 5, 0, 0);
        column->setSpacing(10);
        return column;
    }

    void build_draft()
    {
        auto* form = page();
        auto* target = label("What should Epoch Next look for?", "field");
        m_topic = new QLineEdit;
        m_topic->setMaxLength(320);
        m_topic->setPlaceholderText("Topic or keywords (optional)");
        m_topic->setObjectName("epochTaskTopic");
        m_topic->setAccessibleName(target->text());
        form->addWidget(target);
        form->addWidget(m_topic);
        form->addSpacing(5);
        auto* sites = label("Starting pages", "field");
        m_sites = text_box("Sites", true);
        m_sites->setAccessibleName(sites->text());
        m_sites->setPlaceholderText("Paste up to 8 public HTTPS links,\none per line");
        m_sites->setMaximumHeight(150);
        form->addWidget(sites);
        form->addWidget(m_sites);
        auto* add = button("Current", "Add current page");
        form->addWidget(add, 0, Qt::AlignLeft);
        form->addStretch(1);
        form->addWidget(explanation("Sites can run scripts and see visits. Your usual cookies and sign-ins stay separate. Close the task to clear its session."));
        auto* review = button("Review", "Review steps", true);
        form->addWidget(review);
        connect(add, &QPushButton::clicked, this, [this] {
            if (!m_window.current_tab())
                return;
            auto proposed = m_driver->suggest(m_window.view().url().serialize());
            if (proposed.is_empty()) {
                m_error->setText("Choose a public HTTPS page in this window.");
                m_error->show();
                return;
            }
            auto url = qstring_from_ak_string(proposed);
            if (!m_sites->toPlainText().split('\n').contains(url))
                m_sites->appendPlainText(url);
        });
        connect(review, &QPushButton::clicked, this, [this] {
            QStringList pages;
            for (auto const& line : m_sites->toPlainText().split('\n')) {
                if (!line.trimmed().isEmpty())
                    pages.append(line.trimmed());
            }
            m_driver->prepare(pages, m_topic->text());
        });
    }

    void build_review()
    {
        auto* form = page();
        m_review = text_box("Plan");
        m_review->setAccessibleName("Steps for approval");
        m_later = explanation({});
        auto* controls = new QHBoxLayout;
        auto* back = button("Back", "Back");
        m_approve = button("Approve", {}, true);
        form->addWidget(m_review, 1);
        form->addWidget(m_later);
        controls->addWidget(back);
        controls->addWidget(m_approve, 1);
        form->addLayout(controls);
        connect(back, &QPushButton::clicked, this, [this] {
            if (!m_driver->view())
                m_driver->stop();
            else
                m_driver->change(m_driver->state().get_bool("cancel"sv) == true ? "cancel"sv : "pause"sv);
        });
        connect(m_approve, &QPushButton::clicked, this, [this] { m_driver->approve(); });
    }

    void build_task()
    {
        auto* task = page();
        auto* controls = new QHBoxLayout;
        m_pause = button("Pause", "Pause");
        m_take = button("Take", "Take control");
        m_read = button("Read", "Read again");
        controls->addWidget(m_take, 1);
        controls->addWidget(m_pause, 1);
        controls->addWidget(m_read, 1);
        task->addLayout(controls);
        m_tabs = new QTabBar;
        m_tabs->setObjectName("epochTaskTabs");
        m_tabs->setExpanding(true);
        m_tabs->setDrawBase(false);
        m_tabs->setUsesScrollButtons(false);
        m_tabs->addTab("Actions");
        m_tabs->addTab("Findings");
        m_tabs->addTab("Activity");
        task->addWidget(m_tabs);
        auto* sections = new QStackedWidget;
        task->addWidget(sections, 1);
        auto* tools = new QWidget;
        auto* actions = new QVBoxLayout(tools);
        actions->setContentsMargins(0, 0, 0, 0);
        actions->setSpacing(8);
        m_list = new QListWidget;
        m_list->setObjectName("epochTaskChoices");
        m_list->setAccessibleName("Page controls");
        m_list->setUniformItemSizes(true);
        m_list->setMinimumSize(40, 48);
        m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_list->setTextElideMode(Qt::ElideRight);
        m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_query = new QLineEdit;
        m_query->setObjectName("epochTaskQuery");
        m_query->setMaxLength(160);
        m_query->setPlaceholderText("Search text to type on this site");
        m_query->setAccessibleName("Search text");
        m_stage_action = button("Action", "Review action", true);
        actions->addWidget(m_list, 1);
        actions->addWidget(m_query);
        actions->addWidget(m_stage_action);
        sections->addWidget(tools);
        m_findings = text_box("Findings");
        m_findings->setAccessibleName("Passages by source");
        sections->addWidget(m_findings);
        m_history = text_box("Activity");
        m_history->setAccessibleName("Completed steps");
        sections->addWidget(m_history);
        auto* exports = new QHBoxLayout;
        m_save = button("Note", "Save note", true);
        m_chat = button("Chat", "Review in Chat");
        exports->addWidget(m_save, 1);
        exports->addWidget(m_chat, 1);
        task->addLayout(exports);

        connect(m_tabs, &QTabBar::currentChanged, sections, &QStackedWidget::setCurrentIndex);
        connect(m_tabs, &QTabBar::currentChanged, this, [this] { update_exports(); });
        connect(m_take, &QPushButton::clicked, this, [this] { interrupt(true); });
        connect(m_pause, &QPushButton::clicked, this, [this] { interrupt(false); });
        connect(m_read, &QPushButton::clicked, this, [this] { m_driver->change("return"sv); });
        connect(m_list, &QListWidget::currentRowChanged, this, [this] { select_action(); });
        connect(m_list, &QListWidget::itemActivated, this, [this] {
            if (m_query->isHidden())
                m_stage_action->click();
            else
                m_query->setFocus();
        });
        connect(m_query, &QLineEdit::returnPressed, m_stage_action, &QPushButton::click);
        connect(m_stage_action, &QPushButton::clicked, this, [this] {
            if (auto* item = m_list->currentItem()) {
                auto key = ak_string_from_qstring(item->data(Qt::UserRole).toString());
                m_driver->action(key, m_query->text());
            }
        });
        connect(m_save, &QPushButton::clicked, this, [this] { save(false); });
        connect(m_chat, &QPushButton::clicked, this, [this] { save(true); });
    }

    void select_action()
    {
        auto* action = m_list->currentItem();
        auto search = action && action->data(Qt::UserRole + 1).toString() == "search";
        m_query->setVisible(search);
        m_stage_action->setEnabled(action);
    }

    void save(bool chat)
    {
        if (epoch_presenting(m_window) || !m_window.current_tab())
            return;
        auto result = m_driver->export_result(chat ? "chat"sv : "note"sv);
        if (!result.has_value())
            return;
        auto id = result->get_string("id"sv).value_or(String {});
        if (id.is_empty())
            return;
        auto uri = chat ? MUST(String::formatted("about:chat#context={}", id)) : MUST(String::formatted("about:notes?id={}", id));
        if (auto url = URL::Parser::basic_parse(uri); url.has_value()) {
            tuck_away();
            m_window.new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
            m_window.raise();
            m_window.activateWindow();
        }
    }

    void update_exports()
    {
        auto show = m_tabs->currentIndex() == 1 && m_driver->phase().is_one_of("ready"sv, "paused"sv) && m_has_text;
        m_save->setVisible(show);
        auto chat = show ? Epoch::answer("chat:enabled"sv) : Optional<JsonValue> {};
        m_chat->setVisible(chat.has_value() && chat->is_object() && chat->as_object().get_bool("enabled"sv) == true);
    }

    void render_review(JsonObject const& data)
    {
        auto steps = data.get_array("review"sv);
        if (!steps.has_value())
            return;
        int n = 0;
        QStringList lines;
        if (m_driver->view() && data.get_string("url"sv).has_value())
            lines << "Page\n" + field(data, "url"sv);
        for (auto const& row : steps->values())
            lines << QString("%1.   ").arg(++n) + qstring_from_ak_string(row.as_string());
        m_review->setPlainText(lines.join("\n\n"));
        auto later = data.get_u32("later"sv).value_or(0);
        m_later->setText(later ? QString("Epoch Next will pause before the next %1 steps.").arg(later)
                               : "Only these steps are approved. You can pause or take control at any time.");
        m_approve->setText(n == 1 ? "Run 1 step" : QString("Run %1 steps").arg(n));
    }

    void render_record(JsonObject const& data)
    {
        QStringList steps;
        if (auto entries = data.get_array("completed"sv); entries.has_value()) {
            int n = 0;
            for (auto const& entry : entries->values())
                steps << QString("%1.   ").arg(++n) + qstring_from_ak_string(entry.as_string());
        }
        m_history->setPlainText(steps.isEmpty() ? "No completed steps yet." : steps.join("\n\n"));
        m_has_text = false;
        QStringList findings;
        if (auto sources = data.get_array("sources"sv); sources.has_value()) {
            int n = 0;
            for (auto const& item : sources->values()) {
                auto const& source = item.as_object();
                auto title = field(source, "title"sv);
                auto host = field(source, "host"sv);
                auto url = field(source, "url"sv);
                QStringList excerpts;
                if (auto passages = source.get_array("passages"sv); passages.has_value()) {
                    for (auto const& passage : passages->values())
                        excerpts << qstring_from_ak_string(passage.as_object().get_string("text"sv).value_or(String {}));
                }
                auto summary = excerpts.isEmpty() ? "No readable passages" : source.get_bool("matched"sv) == true ? "Topic match"
                                                                                                                  : "Sample";
                auto line = QString("%1.   %2\n%3\n%4").arg(++n).arg(title.isEmpty() ? host : title, url, summary);
                if (source.get_bool("partial"sv) == true)
                    line += " · Partial page";
                findings << line;
                if (!excerpts.isEmpty()) {
                    m_has_text = true;
                    findings << excerpts;
                }
            }
        }
        m_findings->setPlainText(findings.isEmpty() ? "Passages will appear here after a page is read." : findings.join("\n\n"));
    }

    void render_choices(JsonObject const& data)
    {
        auto previous = m_list->currentRow();
        m_list->clear();
        if (auto choices = data.get_array("choices"sv); choices.has_value()) {
            for (auto const& row : choices->values()) {
                auto const& choice = row.as_object();
                auto kind = field(choice, "kind"sv);
                auto name = field(choice, "label"sv).simplified();
                auto verb = kind == "search" ? "Type" : kind == "section" ? "Jump"
                    : kind == "link"                                      ? "Visit"
                                                                          : "Expand";
                auto* item = new QListWidgetItem(QString(verb) + "   ·   " + name, m_list);
                item->setData(Qt::UserRole, field(choice, "key"sv));
                item->setData(Qt::UserRole + 1, kind);
                item->setToolTip((name + "\n" + field(choice, "href"sv)).trimmed().toHtmlEscaped());
            }
        }
        m_list->setCurrentRow(qMax(0, previous < m_list->count() ? previous : 0));
        select_action();
    }

    void update_desk()
    {
        auto phase = m_driver->phase();
        auto const& data = m_driver->state();
        auto count = data.get_u32("count"sv).value_or(0);
        auto draft = phase == "draft"sv;
        auto review = phase == "review"sv;
        auto ready = phase == "ready"sv;
        auto paused = phase == "paused"sv;
        auto owner = phase == "owner"sv;
        auto running = phase == "running"sv;
        auto error = m_driver->error();
        m_error->setText(error);
        m_error->setVisible(!error.isEmpty());
        m_stage->setCurrentIndex(m_driver->view() ? 1 : 0);
        update_address();
        if (m_link && m_link->active()) {
            m_last_phase = "outside"_string;
            m_was_live |= m_driver->view() != nullptr;
            setProperty("phase", qstring_from_ak_string(phase));
            m_indicator->set_state(m_link->heading(), running);
            m_pages->setCurrentWidget(m_link);
            m_kicker->setText(m_link->reviewing() ? "OUTSIDE REQUEST" : "LOCAL MCP");
            m_heading->setText(m_link->heading());
            m_hint->setText(m_link->caption());
            m_state->setText(m_link->reviewing() ? "Outside tool   ·   Approval needed" : "Outside tool   ·   Separate session");
            m_end->setText(m_link->inviting() ? "Disconnect" : "Back");
            return;
        }
        m_read->setEnabled(m_driver->view() && !m_driver->view()->is_loading() && count < data.get_u32("limit"sv).value_or(0));
        if (phase == m_last_phase && m_last_count == count)
            return;
        auto previous = m_last_phase;
        m_last_phase = phase;
        m_last_count = count;
        setProperty("phase", qstring_from_ak_string(phase));
        auto title = draft ? "New task" : review ? "Check the plan"
            : running                            ? "Working"
            : ready                              ? "Page ready"
            : owner                              ? "Your turn"
                                                 : "Task paused";
        m_heading->setText(title);
        m_indicator->set_state(title, running);
        m_state->setText(count ? QString("Separate session   ·   Step %1 of %2").arg(count).arg(data.get_u32("limit"sv).value_or(0)) : "Separate session");
        m_kicker->setText(draft ? "GET STARTED" : review ? "YOUR APPROVAL"
                : running                                ? "IN PROGRESS"
                : owner                                  ? "MANUAL CONTROL"
                : paused                                 ? "ON HOLD"
                                                         : "NEXT STEP");
        m_end->setText(draft ? "Close" : "End task");
        m_pages->setCurrentIndex(draft ? 0 : review ? 1
                                                    : 2);
        // Keep only one representation of the current review in the widgets.
        if (!review)
            m_review->clear();
        if (!ready) {
            m_list->clear();
            m_query->clear();
        }
        if (draft) {
            m_hint->setText("Read pages, explore their links and save passages with sources. You approve each set of steps.");
            m_address->clear();
            m_address->setToolTip({});
            m_findings->clear();
            m_history->clear();
            m_has_text = false;
            if (!previous.is_empty() && (previous != "review"sv || m_was_live)) {
                m_topic->clear();
                m_sites->clear();
            }
            m_was_live = false;
            return;
        }
        m_was_live |= m_driver->view() != nullptr;
        if (review) {
            m_hint->setText(field(data, "message"sv));
            return render_review(data);
        }
        m_take->setVisible(!owner);
        m_read->setVisible(!running);
        m_read->setText(owner ? "Hand back for review" : "Read again");
        m_pause->setVisible(running);
        render_record(data);
        render_choices(data);
        auto choices = ready && m_list->count();
        m_tabs->setTabEnabled(0, choices);
        m_tabs->setCurrentIndex(choices ? 0 : owner || running ? 2
                                                               : 1);
        update_exports();
        auto message = field(data, "message"sv);
        if (ready)
            message = choices ? "Pick a page action to review, or open Findings to save passages with their sources."
                              : "No supported actions here. Check the findings or take control of this page.";
        if (running)
            message = m_hint->fontMetrics().elidedText(message, Qt::ElideMiddle, m_hint->width() - 3);
        m_hint->setText(message);
    }

    BrowserWindow& m_window;
    Driver* m_driver { nullptr };
    QPointer<Indicator> m_indicator;
    Link* m_link { nullptr };
    QLabel* m_state;
    QPushButton* m_end;
    QStackedWidget* m_stage;
    QLabel* m_address;
    QWidget* m_panel { nullptr };
    QLabel* m_kicker;
    QLabel* m_heading;
    QLabel* m_hint;
    QLabel* m_error;
    QStackedWidget* m_pages;
    QLineEdit* m_topic;
    QPlainTextEdit* m_sites;
    QPlainTextEdit* m_review;
    QLabel* m_later;
    QPushButton* m_approve;
    QPushButton* m_take;
    QPushButton* m_pause;
    QPushButton* m_read;
    QTabBar* m_tabs;
    QListWidget* m_list;
    QLineEdit* m_query;
    QPushButton* m_stage_action;
    QPlainTextEdit* m_findings;
    QPlainTextEdit* m_history;
    QPushButton* m_save;
    QPushButton* m_chat;
    String m_last_phase;
    u32 m_last_count { 0 };
    bool m_has_text { false };
    bool m_was_live { false };
};

static Desk* find_desk(BrowserWindow& window)
{
    return static_cast<Desk*>(window.findChild<QDialog*>("epochGhostDesk", Qt::FindDirectChildrenOnly));
}

}

namespace Ladybird {

void show_epoch_ghosts(WebContentView& view, StringView command, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    if (window->is_private() == WebView::IsPrivate::Yes || epoch_presenting(*window))
        return show_epoch_notice(view, "Open Ghost tabs in a regular window outside presentation mode");
    auto* desk = Ghost::find_desk(*window);
    if (command.is_one_of("pause-task"sv, "take-task"sv)) {
        auto take = command == "take-task"sv;
        if (!desk || !desk->interrupt(take))
            return show_epoch_notice(view, "No live task in this window");
        if (!take && !desk->isVisible())
            show_epoch_notice(view, "Task paused. Open Ghost tabs to resume.");
        return;
    }
    if (command == "agents"sv) {
        auto chat = Epoch::answer("chat:enabled"sv);
        if (!chat.has_value() || !chat->is_object() || chat->as_object().get_bool("enabled"sv) != true)
            return show_epoch_notice(view, "Enable Chat before connecting a local tool");
    }
    if (!desk)
        desk = new Ghost::Desk(*window, input);
    if (command == "agents"sv)
        desk->connect_tool();
    desk->open_task();
}

void pause_epoch_ghosts(BrowserWindow& window)
{
    if (auto* desk = Ghost::find_desk(window)) {
        desk->interrupt(false);
        desk->tuck_away();
    }
}

}
