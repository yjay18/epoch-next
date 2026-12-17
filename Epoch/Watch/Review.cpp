/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Choice.h>
#include <Epoch/Epoch.h>
#include <Epoch/SpaceSwitcher.h>
#include <Epoch/Watch/Source.h>
#include <Epoch/Watch/Watch.h>
#include <LibCore/Promise.h>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>
#include <UI/Qt/Theme.h>

namespace Ladybird::Watch {

namespace {

QString field(JsonObject const& data, StringView key)
{
    return qstring_from_ak_string(data.get_string(key).value_or(String {}));
}

class Review final : public QDialog {
public:
    Review(WebContentView& view, String const& ticket, JsonObject reading, JsonObject plan)
        : QDialog(view.window())
        , m_view(&view)
        , m_url(view.url())
        , m_pid(view.web_content_pid())
        , m_ticket(ticket)
        , m_reading(AK::move(reading))
        , m_plan(AK::move(plan))
    {
        setObjectName("epochWatchReview");
        setWindowTitle("Watch a page value");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowModality(Qt::WindowModal);
        setFixedWidth(438);
        auto colors = Theme::panel();
        auto foreground = Theme::is_dark() ? QColor(20, 23, 30) : QColor(255, 255, 255);
        setStyleSheet(QStringLiteral(R"CSS(
            QDialog { background:%1; }
            QLabel { color:%2; background:transparent; font-size:13px; }
            QLabel[quiet=true] { color:%3; font-size:12px; }
            QLabel#epochWatchValue { font-weight:580; letter-spacing:-.3px; }
            QLabel#epochWatchHost { color:%4; font-weight:570; }
            QLabel#epochWatchProblem { color:%7; }
            QFrame#epochReading { background:%6; border:1px solid %5; border-radius:12px; }
            QLineEdit,QComboBox,QPushButton { color:%2; padding:7px 10px; border:1px solid %5; border-radius:8px; background:%6; min-height:18px; font-size:13px; }
            QComboBox::drop-down { width:26px; border:none; }
            QComboBox::down-arrow { image:none; }
            QComboBox QAbstractItemView { color:%2; background:%1; selection-color:%8; selection-background-color:%4; }
            QComboBox:focus,QPushButton:focus,QLineEdit:focus { border-color:%4; }
            QComboBox:hover,QPushButton:hover { background:%9; }
            QPushButton#epochWatchSave { color:%8; background:%4; border-color:%4; font-weight:600; padding:7px 15px; }
            QPushButton#epochWatchSave:disabled { background:%6; color:%3; border-color:%5; }
        )CSS")
                .arg(colors.surface.name(), colors.text.name(), colors.muted.name(), colors.link.name(), colors.edge.name(QColor::HexArgb), colors.control.name(QColor::HexArgb), colors.warning.name(), foreground.name(), colors.pressed.name(QColor::HexArgb)));

        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(23, 20, 23, 22);
        layout->setSpacing(10);
        auto* heading = label("Watch a value");
        heading->setStyleSheet("font-weight:620;font-size:21px;letter-spacing:-.4px");
        layout->addWidget(heading);
        auto* card = new QFrame(this);
        card->setObjectName("epochReading");
        auto* content = new QVBoxLayout(card);
        content->setContentsMargins(15, 13, 15, 13);
        content->setSpacing(5);
        auto* host = label(field(m_plan, "host"sv));
        host->setObjectName("epochWatchHost");
        content->addWidget(host);
        host->setWordWrap(true);
        host->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto value = field(m_plan, "value"sv);
        auto* current = label(value);
        current->setWordWrap(true);
        current->setObjectName("epochWatchValue");
        current->setStyleSheet(value.size() <= 20 ? "font-size:27px" : "font-size:15px");
        current->setTextInteractionFlags(Qt::TextSelectableByMouse);
        content->addWidget(current);
        // A dialog's first adjustSize() can be capped by the available screen
        // height. The owner must see the entire source and value before saving.
        auto card_width = width() - layout->contentsMargins().left() - layout->contentsMargins().right()
            - content->contentsMargins().left() - content->contentsMargins().right() - 2;
        for (auto* line : { host, current }) {
            line->ensurePolished();
            line->setMinimumHeight(qMax(line->fontMetrics().height(), line->heightForWidth(card_width)));
        }
        card->setMinimumHeight(content->contentsMargins().top() + host->minimumHeight() + content->spacing()
            + current->minimumHeight() + content->contentsMargins().bottom() + 2);
        layout->addWidget(card);
        m_name = new QLineEdit(field(m_plan, "label"sv), this);
        m_name->setObjectName("epochWatchName");
        m_name->setMaxLength(56);
        m_name->setAccessibleName("Label");
        layout->addWidget(label("Label", true));
        layout->addWidget(m_name);
        auto* destinations = new QHBoxLayout;
        auto field_pair = [&](QString const& name, QString const& key, int stretch) {
            auto* stack = new QVBoxLayout;
            stack->setSpacing(6);
            stack->addWidget(label(name, true));
            auto* combo = new EpochChoice(this);
            combo->setAccessibleName(name);
            combo->setObjectName(key);
            combo->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
            stack->addWidget(combo);
            destinations->addLayout(stack, stretch);
            return combo;
        };
        m_board = field_pair("Dashboard", "epochWatchBoard", 1);
        m_frequency = field_pair("Check while open", "epochWatchInterval", 1);
        auto const& boards = *m_plan.get_array("boards"sv);
        for (auto const& b : boards.values())
            m_board->addItem(field(b.as_object(), "name"sv));
        for (auto const& interval : m_plan.get_array("intervals"sv)->values()) {
            auto mins = interval.as_integer<int>();
            auto name = mins == 0 ? QString("Manual only") : mins == 1440 ? QString("Once a day")
                : mins == 60                                              ? QString("Every hour")
                : mins > 60                                               ? QString("Every %1 hours").arg(mins / 60)
                                                                          : QString("Every %1 minutes").arg(mins);
            m_frequency->addItem(name, mins);
        }
        m_frequency->setCurrentIndex(m_frequency->findData(30));
        layout->addLayout(destinations);
        m_existing = new EpochChoice(this);
        m_existing->setObjectName("epochWatchDestination");
        m_existing->setAccessibleName("New or replacement watch");
        m_existing->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        layout->addWidget(m_existing);
        auto* info = label("Epoch Next saves this address and up to 48 readings in this profile. It reads the open tab without reloading it. Set an alert on the dashboard.", true);
        info->setWordWrap(true);
        layout->addWidget(info);
        m_error = label({});
        m_error->setWordWrap(true);
        m_error->setObjectName("epochWatchProblem");
        m_error->hide();
        layout->addWidget(m_error);
        auto* buttons = new QHBoxLayout;
        auto* cancel = new QPushButton("Cancel", this);
        cancel->setAutoDefault(false);
        m_save = new QPushButton("Add to dashboard", this);
        m_save->setObjectName("epochWatchSave");
        m_save->setDefault(true);
        buttons->addStretch();
        buttons->addWidget(cancel);
        buttons->addWidget(m_save);
        layout->addLayout(buttons);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_save, &QPushButton::clicked, this, [this] { save(); });
        connect(m_name, &QLineEdit::textChanged, this, [this] { availability(); });
        connect(m_board, &QComboBox::currentIndexChanged, this, [this] { choices(); });
        connect(m_existing, &QComboBox::currentIndexChanged, this, [this] { availability(); });
        connect(&view, &QObject::destroyed, this, &QDialog::reject);
        auto* host_window = qobject_cast<BrowserWindow*>(view.window());
        if (host_window && host_window->current_tab()) {
            connect(host_window->current_tab(), &Tab::loading_changed, this, &QDialog::reject);
            connect(host_window->current_tab(), &Tab::url_changed, this, &QDialog::reject);
        }
        choices();
        m_name->setFocus();
        m_name->selectAll();
    }

private:
    QLabel* label(QString const& text, bool quiet = false)
    {
        auto* result = new QLabel(this);
        result->setTextFormat(Qt::PlainText);
        result->setText(text);
        result->setProperty("quiet", quiet);
        return result;
    }

    JsonObject const& board() const
    {
        return m_plan.get_array("boards"sv)->at(m_board->currentIndex()).as_object();
    }

    void choices()
    {
        QSignalBlocker blocker(m_existing);
        m_existing->clear();
        m_existing->addItem("Add a new watch");
        for (auto const& prior : board().get_array("same"sv)->values())
            m_existing->addItem("Replace “" + field(prior.as_object(), "label"sv) + "”");
        m_existing->setVisible(m_existing->count() > 1);
        availability();
    }

    void availability()
    {
        bool replacing = m_existing->currentIndex() > 0;
        bool full = !replacing && board().get_bool("full"sv).value_or(true);
        m_save->setText(replacing ? "Replace watch" : "Add to dashboard");
        m_save->setEnabled(!full && !m_name->text().trimmed().isEmpty() && !m_pending);
        m_error->setVisible(full || replacing);
        m_error->setText(full ? "This dashboard has no free watch slots." : "Replacing starts a new history and resets this watch’s alert rule.");
        fit_contents();
    }

    void fit_contents()
    {
        layout()->activate();
        // adjustSize alone can shrink the dialog past a nested card's own
        // minimum. Size to wrapped text at the real width even before show.
        auto height = qMax(layout()->totalMinimumSize().height(), layout()->totalHeightForWidth(width()));
        setMinimumHeight(height);
        resize(width(), height);
    }

    bool current() const
    {
        return m_view && m_view->url() == m_url && m_view->web_content_pid() == m_pid && source(*m_view, true).has_value();
    }

    void save()
    {
        if (m_pending || !current() || !m_save->isEnabled())
            return;
        m_pending = true;
        m_save->setEnabled(false);
        JsonObject proposal;
        proposal.set("id"sv, *board().get_string("id"sv));
        proposal.set("revision"sv, *board().get_string("revision"sv));
        if (auto slot = m_existing->currentIndex(); slot > 0) {
            auto const& prior = board().get_array("same"sv)->at(slot - 1).as_object();
            proposal.set("watch"sv, *prior.get_string("watch"sv));
            proposal.set("version"sv, *prior.get_string("version"sv));
        }
        proposal.set("label"sv, ak_string_from_qstring(m_name->text()));
        proposal.set("interval"sv, m_frequency->currentData().toInt());
        for (auto* control : { static_cast<QWidget*>(m_name), static_cast<QWidget*>(m_frequency), static_cast<QWidget*>(m_existing), static_cast<QWidget*>(m_board) })
            control->setEnabled(false);
        JsonObject request;
        request.set("mode"sv, "choose"_string);
        request.set("ticket"sv, m_ticket);
        auto command = MUST(String::formatted("watch:{}", request.serialized()));
        QTimer::singleShot(6500, this, [this] {
            if (m_pending)
                fail("The page did not respond. Pick the value again.");
        });
        auto check = [self = QPointer<Review>(this), proposal = AK::move(proposal)](String const& raw) mutable {
            if (!self || !self->m_pending || !self->isVisible())
                return;
            if (!self->current())
                return self->reject();
            auto reading = JsonValue::from_string(raw);
            if (reading.is_error() || !reading.value().is_object() || reading.value().as_object().serialized() != self->m_reading.serialized())
                return self->fail("This value changed while you were reviewing it. Pick it again.");
            proposal.set("reading"sv, self->m_reading);
            proposal.set("page"sv, source(*self->m_view, true).release_value());
            auto result = Epoch::answer("dashboard:watchCreate"sv, AK::move(proposal));
            if (!result.has_value() || !result->is_object() || result->as_object().get_bool("ok"sv) != true) {
                auto error = result.has_value() && result->is_object() ? field(result->as_object(), "message"sv) : QString {};
                return self->fail(error.isEmpty() ? "Couldn’t save the watch." : error);
            }
            auto address = MUST(String::formatted("about:dashboard?id={}", *self->board().get_string("id"sv)));
            auto* host = qobject_cast<BrowserWindow*>(self->m_view->window());
            self->m_pending = false;
            self->accept();
            if (host)
                open_epoch_landing(*host, address);
        };
        m_view->request_epoch_page_tool(AK::move(command))->when_resolved(AK::move(check));
    }

    void fail(QString const& message)
    {
        m_pending = false;
        m_error->setText(message);
        m_error->show();
        fit_contents();
    }

    QPointer<WebContentView> m_view;
    URL::URL m_url;
    pid_t m_pid;
    String m_ticket;
    JsonObject m_reading;
    JsonObject m_plan;
    QComboBox* m_board;
    QComboBox* m_frequency;
    QComboBox* m_existing;
    QLineEdit* m_name;
    QLabel* m_error;
    QPushButton* m_save;
    bool m_pending { false };
};

}

void review(WebContentView& view, String const& name, String const& ticket, JsonObject const& reading)
{
    auto page = source(view, true);
    if (!page.has_value())
        return;
    JsonObject request;
    request.set("page"sv, page.release_value());
    request.set("reading"sv, reading);
    request.set("label"sv, name);
    request.set("interval"sv, 30);
    auto plan = Epoch::answer("dashboard:watchPreview"sv, AK::move(request));
    if (!plan.has_value() || !plan->is_object() || !plan->as_object().has_array("boards"sv)) {
        auto error = plan.has_value() && plan->is_object() ? field(plan->as_object(), "message"sv) : QString {};
        return show_epoch_notice(view, error.isEmpty() ? "Pick a different value" : error);
    }
    auto* dialog = new Review(view, ticket, reading, plan->as_object());
    dialog->open();
}

}
