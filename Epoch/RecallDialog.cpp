/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/Keychain.h>
#include <Epoch/Recall.h>
#include <Epoch/RecallResults.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebView/HistoryStore.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird::Recall {

static bool can_unlock()
{
#if defined(AK_OS_MACOS) || defined(AK_OS_LINUX)
    return Epoch::secret_store_available() && !Application::the().profile_is_temporary() && QGuiApplication::platformName() != "offscreen";
#else
    return false;
#endif
}

static QString unlock_prompt_label()
{
#if defined(AK_OS_MACOS)
    return QStringLiteral("Unlock with Keychain");
#else
    return QStringLiteral("Unlock with keyring");
#endif
}

static QString unlock_error_label()
{
#if defined(AK_OS_MACOS)
    return QStringLiteral("Keychain could not open this archive. No pages were saved.");
#else
    return QStringLiteral("System keyring could not open this archive. No pages were saved.");
#endif
}

static QString persistent_profile_hint()
{
#if defined(AK_OS_MACOS)
    return QStringLiteral("Page archiving needs a persistent macOS profile. Search is still available.");
#else
    return QStringLiteral("Page archiving needs a persistent profile and system keyring. Search is still available.");
#endif
}

static bool chat_enabled()
{
    auto status = Epoch::answer("chat:enabled"sv);
    return status.has_value() && status->is_object() && status->as_object().get_bool("enabled"sv).value_or(false);
}

static u64 s_owner;

class Dialog final : public QDialog {
public:
    explicit Dialog(BrowserWindow& window)
        : QDialog(&window)
        , m_window(&window)
        , m_owner(++s_owner)
    {
        setObjectName("epochRecallDialog");
        setWindowTitle("Recall");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowModality(Qt::WindowModal);
        resize(724, 556);
        setMinimumSize(500, 480);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(21, 14, 21, 15);
        layout->setSpacing(10);
        auto* header = new QHBoxLayout;
        auto* heading = new QLabel("Recall");
        heading->setStyleSheet("font-weight:600; font-size:23px");
        header->addWidget(heading);
        auto* hint = new QLabel("On this device");
        hint->setStyleSheet("font-size:12px; color:palette(placeholder-text)");
        header->addSpacing(3);
        header->addWidget(hint);
        header->addStretch();
        m_options = button("Page archive");
        m_options->setObjectName("epochRecallOptions");
        m_options->setEnabled(false);
        if (!Epoch::secret_store_available())
            m_options->hide();
        header->addWidget(m_options);
        layout->addLayout(header);
        m_stack = new QStackedWidget;
        layout->addWidget(m_stack, 1);
        setup_search();
        setup_options();
        m_error = label({});
        m_error->hide();
        layout->addWidget(m_error);

        connect(m_options, &QPushButton::clicked, this, [this] {
            auto opening = m_stack->currentIndex() == 0;
            m_stack->setCurrentIndex(opening ? 1 : 0);
            m_options->setText(opening ? "Back to search" : m_summary);
            m_error->hide();
            if (!opening) {
                m_query->setFocus();
                refresh();
            }
        });
        connect(this, &QDialog::finished, this, [this] { release(); });
    }

    ~Dialog() override { release(); }

    void start(StringView input)
    {
        auto draft = Epoch::answer("recall:draft"sv, MUST(String::from_utf8(input)));
        if (draft.has_value() && draft->is_string())
            m_query->setText(qstring_from_ak_string(draft->as_string()));
        show();
        m_query->setFocus();
        m_query->selectAll();
        m_count->setText("Searching your library…");
        QTimer::singleShot(0, this, [this] {
            if (m_closed || !m_window)
                return;
            auto job = request("open"sv);
            job.set("chat"sv, chat_enabled());
            // Only Tab metadata is needed here, even for discarded tabs.
            size_t bytes = 0;
            JsonArray tabs;
            for (int i = 0; i < m_window->tab_count() && tabs.size() < 512; ++i) {
                auto* tab = m_window->tab_at(i);
                auto url = tab->url();
                if (url.includes_credentials() || !url.scheme().is_one_of("http"sv, "https"sv))
                    continue;
                auto address = url.serialize();
                if (address.bytes().size() > 4096)
                    continue;
                auto title = ak_string_from_qstring(tab->title().left(400));
                bytes += address.bytes().size() + title.bytes().size();
                if (bytes > MiB)
                    break;
                JsonObject row;
                row.set("id"sv, static_cast<u64>(m_tabs.size()));
                row.set("url"sv, AK::move(address));
                row.set("title"sv, AK::move(title));
                row.set("at"sv, static_cast<i64>(QDateTime::currentMSecsSinceEpoch()));
                tabs.must_append(AK::move(row));
                m_tabs.append(tab);
            }
            job.set("tabs"sv, AK::move(tabs));
            JsonArray history;
            for (auto& visit : Application::history_store().recent_pages(1500)) {
                if (visit.title.bytes().size() > 2048)
                    continue;
                bytes += visit.url.bytes().size() + visit.title.bytes().size();
                if (bytes > 2 * MiB)
                    break;
                JsonObject row;
                row.set("url"sv, AK::move(visit.url));
                row.set("title"sv, AK::move(visit.title));
                row.set("at"sv, visit.visited_at.milliseconds_since_epoch());
                history.must_append(AK::move(row));
            }
            job.set("history"sv, AK::move(history));
            submit(AK::move(job), response());
        });
    }

private:
    static QLabel* label(QString const& text)
    {
        auto* value = new QLabel;
        value->setTextFormat(Qt::PlainText);
        value->setWordWrap(true);
        value->setText(text);
        return value;
    }

    static QPushButton* button(QString const& text)
    {
        auto* result = new QPushButton(text);
        result->setAutoDefault(false);
        return result;
    }

    JsonObject request(StringView op) const
    {
        JsonObject job;
        job.set("op"sv, op);
        job.set("owner"sv, m_owner);
        return job;
    }

    void release()
    {
        if (m_closed)
            return;
        m_closed = true;
        m_delay.stop();
        submit(request("close"sv));
    }

    void setup_search()
    {
        auto* panel = new QWidget;
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(8);
        auto* bar = new QHBoxLayout;
        m_query = new QLineEdit;
        m_query->setObjectName("epochRecallQuery");
        m_query->setClearButtonEnabled(true);
        m_query->setMaxLength(400);
        m_query->setPlaceholderText("Search tabs, visits, notes, saved reading and more");
        m_query->setAccessibleName("Search this library");
        m_query->setMinimumHeight(36);
        m_query->setTextMargins(8, 0, 8, 0);
        auto font = m_query->font();
        font.setPixelSize(16);
        m_query->setFont(font);
        m_query->installEventFilter(this);
        bar->addWidget(m_query, 1);
        m_filter = new QComboBox;
        m_filter->setObjectName("epochRecallFilter");
        m_filter->setAccessibleName("Filter results");
        m_filter->addItem("All sources", "");
        for (auto const& category : categories) {
            if (QString(category.id) != "chat" || chat_enabled())
                m_filter->addItem(category.label, category.id);
        }
        bar->addWidget(m_filter);
        layout->addLayout(bar);
        m_rows = new QListWidget;
        m_rows->setObjectName("epochRecallResults");
        m_rows->setFrameShape(QFrame::NoFrame);
        m_rows->setUniformItemSizes(true);
        m_rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_rows->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_rows->setItemDelegate(new ResultDelegate(m_rows));
        m_rows->setMouseTracking(true);
        m_rows->setSpacing(1);
        m_rows->installEventFilter(this);
        layout->addWidget(m_rows, 1);

        m_message = label("No matches. Try fewer words or choose a different source.");
        m_message->setAlignment(Qt::AlignCenter);
        m_message->hide();
        layout->addWidget(m_message, 1);
        auto* footer = new QHBoxLayout;
        m_count = new QLabel;
        m_count->setTextFormat(Qt::PlainText);
        m_count->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        footer->addWidget(m_count, 1);
        m_forget = button("Forget page");
        m_forget->hide();
        footer->addWidget(m_forget);
        m_open = button("Open");
        m_open->setObjectName("epochRecallOpen");
        m_open->setEnabled(false);
        footer->addWidget(m_open);
        layout->addLayout(footer);
        m_stack->addWidget(panel);
        m_delay.setSingleShot(true);
        connect(&m_delay, &QTimer::timeout, this, [this] { search(); });
        connect(m_query, &QLineEdit::textChanged, this, [this] { refresh(90); });
        connect(m_filter, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
        connect(m_rows, &QListWidget::currentRowChanged, this, [this] { describe(); });
        connect(m_rows, &QListWidget::itemActivated, this, [this] { navigate(); });
        connect(m_open, &QPushButton::clicked, this, [this] { navigate(); });
        connect(m_forget, &QPushButton::clicked, this, [this] {
            auto* row = m_rows->currentItem();
            if (!m_busy && row && row->data(Kind) == "page") {
                auto job = request("forget"sv);
                job.set("id"sv, ak_string_from_qstring(row->data(Identifier).toString()));
                change(AK::move(job));
            }
        });
    }

    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (event->type() != QEvent::KeyPress)
            return false;
        int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            navigate();
            return true;
        }
        if (object == m_query && (key == Qt::Key_Up || key == Qt::Key_Down) && m_rows->count()) {
            int index = m_rows->currentRow() + (key == Qt::Key_Up ? -1 : 1);
            m_rows->setCurrentRow(qBound(0, index, m_rows->count() - 1));
            return true;
        }
        return false;
    }

    void refresh(int delay = 0)
    {
        ++m_version;
        m_open->setEnabled(false);
        m_forget->hide();
        if (m_ready && !m_busy && m_stack->currentIndex() == 0)
            m_delay.start(delay);
    }

    void search()
    {
        if (m_busy || !m_ready || m_closed || m_searching || m_stack->currentIndex() != 0)
            return;
        m_searching = true;
        auto job = request("query"sv);
        job.set("chat"sv, chat_enabled());
        job.set("text"sv, ak_string_from_qstring(m_query->text()));
        if (m_filter->currentIndex())
            job.set("kind"sv, ak_string_from_qstring(m_filter->currentData().toString()));
        submit(AK::move(job), [self = QPointer<Dialog>(this), version = m_version](JsonObject const& result) {
            if (!self || self->m_closed)
                return;
            self->m_searching = false;
            if (self->m_version != version) {
                self->search();
                return;
            }
            self->m_shown = version;
            auto* rows = self->m_rows;
            rows->clear();
            if (auto items = result.get_array("items"sv); items.has_value()) {
                for (auto& item : items->values()) {
                    if (item.is_object())
                        append_row(*rows, item.as_object());
                }
            }
            self->m_partial = result.get_bool("partial"sv).value_or(false);
            if (!result.get_bool("ok"sv).value_or(false))
                self->error(result);
            else
                self->m_error->hide();
            rows->setVisible(rows->count());
            self->m_message->setVisible(!rows->count());
            rows->setCurrentRow(rows->count() ? 0 : -1);
            self->describe();
        });
    }

    void describe()
    {
        auto* row = m_rows->currentItem();
        auto kind = row ? row->data(Kind).toString() : QString {};
        m_forget->setVisible(kind == "page");
        m_open->setEnabled(row && !m_busy && m_shown == m_version);
        m_open->setText(kind == "tab" ? "Switch to tab" : kind == "page" || kind == "history" ? "Visit page"
                                                                                              : "Open");
        auto text = QString("%1 %2").arg(m_rows->count()).arg(m_rows->count() == 1 ? "match" : "matches");
        if (m_rows->count() == 40)
            text = "Top 40 matches";
        if (m_partial)
            text += "   ·   Limited index";
        if (row && !row->data(Address).toString().isEmpty())
            text += "   ·   " + QUrl(row->data(Address).toString()).host();
        m_count->setText(text);
    }

    void navigate()
    {
        auto* row = m_rows->currentItem();
        if (!row || m_closed || m_version != m_shown || m_busy || !m_window || m_stack->currentIndex() != 0)
            return;
        auto kind = row->data(Kind).toString();
        auto id = row->data(Identifier).toString();
        auto address = ak_string_from_qstring(row->data(Address).toString());
        if (kind == "tab") {
            bool valid = false;
            auto index = id.toInt(&valid);
            auto* tab = valid && index >= 0 && index < m_tabs.size() ? m_tabs[index].data() : nullptr;
            if (!tab || m_window->tab_index(tab) < 0 || tab->url().serialize() != address) {
                warn("That tab changed. Reopen Recall to refresh the list.");
                return;
            }
            m_window->activate_tab(m_window->tab_index(tab));
            accept();
            return;
        }
        bool external = kind == "history" || kind == "page";
        if (!external) {
            // Derive local routes here. Neither a saved URL nor a title can
            // open an internal page or issue a location bar command.
            auto valid_id = ak_string_from_qstring(id);
            if (valid_id.bytes().size() != (kind == "note" || kind == "drawing" ? 16u : 32u))
                return;
            for (auto byte : valid_id.bytes()) {
                if (!is_ascii_hex_digit(byte))
                    return;
            }
            StringView page;
            if (kind == "note")
                page = "notes"sv;
            else if (kind == "drawing")
                page = "draw"sv;
            else if (kind == "space")
                page = "spaces"sv;
            else if (kind == "reading")
                page = "reading-list"sv;
            else if (kind == "chat" && chat_enabled())
                page = "chat"sv;
            else
                return;
            address = MUST(String::formatted("about:{}?id={}", page, valid_id));
        }
        auto url = URL::Parser::basic_parse(address);
        if (!url.has_value() || (external && (url->includes_credentials() || !url->scheme().is_one_of("http"sv, "https"sv))))
            return;
        if (!m_window->activate_tab_with_url(*url, URL::ExcludeFragment::No))
            m_window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        accept();
    }

    void setup_options()
    {
        auto* panel = new QWidget;
        auto* layout = new QVBoxLayout(panel);
        layout->setContentsMargins(2, 0, 2, 0);
        layout->setSpacing(10);
        m_state = label("Page archive");
        m_state->setStyleSheet("font-weight:600; font-size:17px");
        layout->addWidget(m_state);
        auto* description = label("Optionally save the address, title and up to 16 KB of text from regular web pages after 20 seconds of active reading. Private windows are excluded. Pages with passwords and some sensitive addresses are skipped, but other personal text can be saved.");
        layout->addWidget(description);
#if defined(AK_OS_MACOS)
        layout->addWidget(label("The archive is encrypted on this Mac with a key in Keychain. Unlock it after each restart. Clearing browsing history leaves the archive intact. You can erase it below."));
#else
        layout->addWidget(label("The archive is encrypted on this computer with a key in your system keyring. Unlock it after each restart. Clearing browsing history leaves the archive intact. You can erase it below."));
#endif
        m_unlock = button("Enable page archive");
        m_unlock->setObjectName("epochRecallUnlock");
        layout->addWidget(m_unlock, 0, Qt::AlignLeft);
        m_controls = new QWidget;
        auto* controls = new QVBoxLayout(m_controls);
        controls->setContentsMargins(0, 0, 0, 0);
        auto* retention = new QHBoxLayout;
        m_pause = new QCheckBox("Pause saving pages");
        retention->addWidget(m_pause);
        retention->addStretch();
        retention->addWidget(label("Keep pages for"));
        m_days = new QComboBox;
        for (auto days : { 30, 90, 365 })
            m_days->addItem(QString("%1 days").arg(days), days);
        retention->addWidget(m_days);
        controls->addLayout(retention);
        controls->addWidget(label("Exclude sites and their subdomains. Applying changes also erases matching archived pages."));
        m_sites = new QPlainTextEdit;
        m_sites->setPlaceholderText("One site per line, such as example.org");
        m_sites->setTabChangesFocus(true);
        m_sites->setAccessibleName("Excluded sites");
        m_sites->setMinimumHeight(64);
        controls->addWidget(m_sites);
        layout->addWidget(m_controls, 1);
        m_detail = label({});
        layout->addWidget(m_detail);
        m_space = new QWidget;
        layout->addWidget(m_space, 1);
        auto* footer = new QHBoxLayout;
        m_clear = button("Erase archive…");
        m_clear->setObjectName("epochRecallErase");
        footer->addWidget(m_clear);
        footer->addStretch();
        m_lock = button("Lock now");
        m_lock->setObjectName("epochRecallLock");
        footer->addWidget(m_lock);
        m_apply = button("Apply changes");
        m_apply->setObjectName("epochRecallApply");
        footer->addWidget(m_apply);
        layout->addLayout(footer);
        m_stack->addWidget(panel);
        connect(m_unlock, &QPushButton::clicked, this, [this] {
            if (m_busy || !can_unlock() || m_slot.is_empty())
                return;
            auto slot = m_slot;
            QPointer<Dialog> self(this);
            pending();
            Epoch::Keychain::unlock_recall_async(slot, m_create, m_owner, [self](u64 ticket) {
                if (!self || self->m_closed)
                    return;
                if (ticket) {
                    poll(ticket, self->response());
                } else {
                    self->ready();
                    self->warn(unlock_error_label());
                }
            });
        });
        connect(m_lock, &QPushButton::clicked, this, [this] { change(request("lock"sv)); });
        connect(m_clear, &QPushButton::clicked, this, [this] {
            auto* dialog = new QMessageBox(QMessageBox::Warning, "Erase archived pages?", "All pages saved by Recall will be permanently deleted. Your settings, browsing history, reading list and notes are kept.", QMessageBox::Cancel, this);
            dialog->setAttribute(Qt::WA_DeleteOnClose);
            auto* erase = dialog->addButton("Erase pages", QMessageBox::DestructiveRole);
            dialog->setDefaultButton(QMessageBox::Cancel);
            connect(dialog, &QMessageBox::finished, this, [this, dialog, erase] {
                if (dialog->clickedButton() == erase) {
                    auto job = request("clear"sv);
                    job.set("confirm"sv, true);
                    change(AK::move(job));
                }
            });
            dialog->open();
        });
        connect(m_apply, &QPushButton::clicked, this, [this] {
            if (m_sites->toPlainText().size() > 52'000) {
                warn("Enter at most 200 site names.");
                return;
            }
            JsonArray sites;
            for (auto const& site : m_sites->toPlainText().split('\n')) {
                if (!site.trimmed().isEmpty())
                    sites.must_append(ak_string_from_qstring(site.trimmed()));
            }
            JsonObject prefs;
            prefs.set("excluded"sv, AK::move(sites));
            prefs.set("paused"sv, m_pause->isChecked());
            prefs.set("days"sv, m_days->currentData().toInt());
            auto job = request("settings"sv);
            job.set("settings"sv, AK::move(prefs));
            change(AK::move(job));
        });
    }

    void pending()
    {
        m_busy = true;
        m_stack->setEnabled(false);
        m_options->setEnabled(false);
        m_error->hide();
        ++m_version;
        m_rows->clear();
    }

    void ready()
    {
        m_busy = false;
        m_ready = true;
        m_stack->setEnabled(true);
        m_options->setEnabled(true);
    }

    void change(JsonObject job)
    {
        if (m_busy || m_closed)
            return;
        pending();
        submit(AK::move(job), response());
    }

    void warn(QString const& message)
    {
        m_error->setText(message);
        m_error->show();
    }

    void error(JsonObject const& result)
    {
        auto text = string_field(result, "message"sv);
        warn(text.isEmpty() ? "Local search is busy. Reopen Recall in a moment." : text);
    }

    Reply response()
    {
        return [self = QPointer<Dialog>(this)](JsonObject const& result) {
            if (!self || self->m_closed)
                return;
            if (!result.get_bool("ok"sv).value_or(false)) {
                if (self->m_ready)
                    self->ready();
                self->error(result);
                return;
            }
            self->ready();
            self->status(result);
            self->refresh();
        };
    }

    void status(JsonObject const& data)
    {
        auto state = string_field(data, "state"sv);
        bool unlocked = state == "unlocked";
        m_create = state == "off";
        m_slot = data.get_string("slot"sv).value_or(String {});
        m_unlock->setVisible(Epoch::secret_store_available() && !unlocked);
        m_unlock->setEnabled(can_unlock() && !m_slot.is_empty());
        m_unlock->setText(m_create ? "Enable page archive" : unlock_prompt_label());
        m_clear->setVisible(!m_create);
        m_clear->setEnabled(can_unlock());
        m_lock->setVisible(unlocked);
        m_controls->setVisible(unlocked);
        m_space->setVisible(!unlocked);
        m_apply->setVisible(unlocked);
        bool paused = true;
        if (auto prefs = data.get_object("preferences"sv); unlocked && prefs.has_value()) {
            paused = prefs->get_bool("paused"sv).value_or(true);
            m_pause->setChecked(paused);
            m_days->setCurrentIndex(m_days->findData(prefs->get_integer<int>("days"sv).value_or(90)));
            QStringList sites;
            if (auto entries = prefs->get_array("excluded"sv); entries.has_value()) {
                for (auto const& entry : entries->values()) {
                    if (entry.is_string())
                        sites.append(qstring_from_ak_string(entry.as_string()));
                }
            }
            m_sites->setPlainText(sites.join('\n'));
        } else {
            m_sites->clear();
            m_pause->setChecked(false);
        }
        watch(unlocked && !paused);
        QString mode = m_create ? "Off" : state == "unavailable" ? "Unavailable"
            : !unlocked                                          ? "Locked"
            : paused                                             ? "Paused"
                                                                 : "On";
        m_summary = "Page archive  ·  " + mode;
        if (m_stack->currentIndex() == 0)
            m_options->setText(m_summary);
        m_state->setText(m_summary);
        if (unlocked) {
            auto count = data.get_integer<int>("count"sv).value_or(0);
            auto bytes = data.get_integer<int>("bytes"sv).value_or(0);
            auto size = bytes < 1024 ? QString("%1 bytes").arg(bytes) : bytes < 1048576 ? QString("%1 KB").arg(bytes / 1024)
                                                                                        : QString("%1 MB").arg(bytes / 1048576.0, 0, 'f', 1);
            auto details = QString("%1 of 2,000 pages   ·   %2 of 32 MB").arg(count).arg(size);
            auto unavailable = data.get_integer<int>("unavailable"sv).value_or(0);
            if (unavailable)
                details += QString("   ·   %1 unreadable").arg(unavailable);
            m_detail->setText(details);
        } else if (!can_unlock()) {
            m_detail->setText(persistent_profile_hint());
        } else {
            m_detail->setText("Search your existing library without enabling the page archive.");
        }
        auto issue = string_field(data, "error"sv);
        if (!issue.isEmpty())
            m_detail->setText(issue);
    }

    QPointer<BrowserWindow> m_window;
    u64 m_owner;
    QList<QPointer<Tab>> m_tabs;
    QTimer m_delay;
    QStackedWidget* m_stack {};
    QLineEdit* m_query {};
    QComboBox* m_filter {};
    QListWidget* m_rows {};
    QPushButton* m_options {};
    QPushButton* m_open {};
    QPushButton* m_forget {};
    QLabel* m_count {};
    QLabel* m_error {};
    QLabel* m_message {};
    QLabel* m_state {};
    QLabel* m_detail {};
    QPushButton* m_unlock {};
    QPushButton* m_lock {};
    QPushButton* m_clear {};
    QPushButton* m_apply {};
    QWidget* m_controls {};
    QWidget* m_space {};
    QPlainTextEdit* m_sites {};
    QCheckBox* m_pause {};
    QComboBox* m_days {};
    QString m_summary;
    String m_slot;
    u64 m_version { 0 };
    u64 m_shown { 0 };
    bool m_create { false };
    bool m_ready { false };
    bool m_closed { false };
    bool m_searching { false };
    bool m_partial { false };
    bool m_busy { false };
};

}

namespace Ladybird {

void show_epoch_recall(WebContentView& view, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || view.is_private() == WebView::IsPrivate::Yes || window->is_private() == WebView::IsPrivate::Yes) {
        show_epoch_notice(view, "Recall is available in regular windows");
        return;
    }
    static QPointer<Recall::Dialog> current;
    if (current && current->isVisible())
        current->close();
    current = new Recall::Dialog(*window);
    current->start(input);
}

}
