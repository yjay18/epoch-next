/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Epoch.h>
#include <Epoch/QuickFind.h>
#include <Epoch/RecallResults.h>
#include <Epoch/Spaces.h>
#include <Epoch/SplitView.h>
#include <Epoch/TabGroups.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/ActivateTab.h>
#include <LibWebView/AutocompleteService.h>
#include <LibWebView/HistoryStore.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/Bookmarks.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {

namespace {

struct Match {
    QString title;
    QString detail;
    Optional<URL::URL> address;
    QPointer<Tab> tab;
    JsonObject space;
    int number { 0 };
    u64 recent { 0 };
    QString badge;
};

static QString site(URL::URL const& url)
{
    auto short_url = QUrl(qstring_from_ak_string(url.serialize())).adjusted(QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
    auto label = short_url.toDisplayString(QUrl::RemoveScheme | QUrl::StripTrailingSlash);
    return label.mid(label.startsWith("//") ? 2 : 0, 320);
}

class QuickFind final : public QDialog {
public:
    QuickFind(BrowserWindow& window, JsonObject const& command)
        : QDialog(&window, Qt::Sheet)
        , m_window(&window)
        , m_source(window.current_tab())
        , m_address(m_source->url())
        , m_scope(Recall::string_field(command, "scope"sv))
    {
        setObjectName("epochQuickFind");
        setWindowTitle(Recall::string_field(command, "title"sv));
        setWindowModality(Qt::WindowModal);
        setAttribute(Qt::WA_DeleteOnClose);
        resize(660, 506);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 13, 18, 14);
        layout->setSpacing(9);
        auto* top = new QHBoxLayout;
        auto* heading = new QLabel(windowTitle());
        heading->setStyleSheet("font-size:20px; font-weight:600");
        top->addWidget(heading);
        top->addStretch();
        auto* hint = new QLabel(local() ? "This window" : "On this device");
        hint->setStyleSheet("font-size:12px; color:palette(placeholder-text)");
        top->addWidget(hint);
        layout->addLayout(top);
        m_query = new QLineEdit;
        m_query->setObjectName("epochLookupQuery");
        m_query->setMaxLength(256);
        m_query->setText(Recall::string_field(command, "query"sv));
        m_query->setPlaceholderText(local() ? "Title, site or tab number, for example #3" : "Search");
        m_query->setAccessibleName(windowTitle());
        m_query->setClearButtonEnabled(true);
        m_query->setTextMargins(8, 0, 7, 0);
        m_query->setMinimumHeight(36);
        m_query->setStyleSheet("font-size:16px");
        m_query->installEventFilter(this);
        layout->addWidget(m_query);
        m_results = new QListWidget;
        m_results->setObjectName("epochLookupResults");
        m_results->setAccessibleName("Matches");
        m_results->setFrameShape(QFrame::NoFrame);
        m_results->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_results->setItemDelegate(new Recall::ResultDelegate(m_results));
        m_results->setMouseTracking(true);
        m_results->installEventFilter(this);
        m_results->setSpacing(1);
        layout->addWidget(m_results, 1);
        m_empty = new QLabel;
        m_empty->setTextFormat(Qt::PlainText);
        m_empty->setAlignment(Qt::AlignCenter);
        layout->addWidget(m_empty, 1);
        auto* bottom = new QHBoxLayout;
        m_status = new QLabel;
        m_status->setTextFormat(Qt::PlainText);
        m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        bottom->addWidget(m_status, 1);
        auto* cancel = new QPushButton("Cancel");
        cancel->setAutoDefault(false);
        bottom->addWidget(cancel);
        m_open = new QPushButton(m_scope == "split" ? "Split" : m_scope == "tabs" ? "Switch" : "Open");
        m_open->setObjectName("epochLookupOpen");
        m_open->setDefault(true);
        bottom->addWidget(m_open);
        layout->addLayout(bottom);
        m_delay.setSingleShot(true);
        connect(&m_delay, &QTimer::timeout, this, [this] { search(false); });
        connect(m_query, &QLineEdit::textChanged, this, [this] {
            ++m_generation;
            m_open->setEnabled(false);
            m_results->setEnabled(false);
            m_delay.start(local() ? 24 : 90);
        });
        connect(m_results, &QListWidget::itemActivated, this, [this] { choose(); });
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        connect(m_open, &QPushButton::clicked, this, [this] { choose(); });
    }

    ~QuickFind() override
    {
        if (m_history.has_value())
            Application::the().autocomplete_service().unregister_client(*m_history);
    }

    void open_search()
    {
        search(true);
        if (!m_done) {
            show();
            m_query->setFocus();
            m_query->selectAll();
        }
    }

private:
    bool local() const { return m_scope == "tabs" || m_scope == "split"; }

    bool eventFilter(QObject* watched, QEvent* e) override
    {
        if ((watched == m_query || watched == m_results) && e->type() == QEvent::KeyPress) {
            auto key = static_cast<QKeyEvent*>(e)->key();
            if (key == Qt::Key_Return || key == Qt::Key_Enter) {
                choose();
                return true;
            }
            if (watched == m_query && (key == Qt::Key_Down || key == Qt::Key_Up)) {
                if (auto n = m_results->count(); n && m_results->isEnabled())
                    m_results->setCurrentRow((m_results->currentRow() + (key == Qt::Key_Down ? 1 : -1) + n) % n);
                return true;
            }
        }
        return QDialog::eventFilter(watched, e);
    }

    void tabs()
    {
        QHash<int, QString> labels;
        auto groups = epoch_group_slots(*m_window);
        for (auto const& group : groups.values()) {
            auto const& info = group.as_object();
            auto name = Recall::string_field(info, "name"sv);
            for (auto const& slot : info.get_array("slots"sv)->values())
                labels.insert(slot.as_integer<int>(), name);
        }
        for (int i = 0; i < m_window->tab_count() && m_items.size() < 2048; ++i) {
            auto* tab = m_window->tab_at(i);
            if (!tab)
                continue;
            auto url = tab->url();
            bool web = !url.includes_credentials() && url.scheme().is_one_of("http"sv, "https"sv);
            if (m_scope == "split" && (!web || tab == m_source))
                continue;
            auto label = labels.value(i);
            auto detail = web ? site(url) : url.scheme() == "about"sv ? QStringLiteral("Browser page") : QStringLiteral("Local tab");
            if (!label.isEmpty())
                detail += "   ·   " + label;
            if (tab == m_source)
                detail += "   ·   Current";
            if (tab->is_pinned())
                detail += "   ·   Pinned";
            if (!tab->is_loaded())
                detail += "   ·   Sleeping";
            if (epoch_has_split(*tab))
                detail += "   ·   Split";
            m_items.append(Match {
                .title = tab->title().left(280),
                .detail = detail,
                .address = AK::move(url),
                .tab = tab,
                .space = {},
                .number = i + 1,
                .recent = tab->property("epochVisited").toULongLong(),
                .badge = QString("#%1").arg(i + 1),
            });
        }
    }

    void spaces(String const& query)
    {
        JsonObject filter;
        filter.set("query"sv, query);
        auto state = Epoch::answer("spaces:list"sv, AK::move(filter));
        if (!state.has_value() || !state->is_object())
            return;
        auto items = state->as_object().get_array("items"sv);
        if (!items.has_value())
            return;
        for (auto const& value : items->values()) {
            auto const& space = value.as_object();
            auto count = space.get_integer<int>("count"sv).value_or(0);
            Match row;
            row.title = Recall::string_field(space, "name"sv);
            row.detail = count == 0 ? QStringLiteral("Starts on Home") : count == 1 ? QStringLiteral("1 saved tab") : QString("%1 saved tabs").arg(count);
            row.space.set("id"sv, space.get_string("id"sv).value_or(String {}));
            row.space.set("revision"sv, space.get_string("revision"sv).value_or(String {}));
            m_items.append(AK::move(row));
        }
    }

    void pages(Vector<WebView::AutocompleteSuggestion> const& suggestions, WebView::AutocompleteSuggestionSource source)
    {
        for (auto const& suggestion : suggestions) {
            if (suggestion.source != source)
                continue;
            auto address = URL::Parser::basic_parse(suggestion.text);
            if (!address.has_value() || address->includes_credentials() || !address->scheme().is_one_of("http"sv, "https"sv))
                continue;
            Match row;
            row.detail = site(*address);
            row.title = qstring_from_ak_string(suggestion.title.value_or(String {})).left(280);
            if (suggestion.subtitle.has_value() && source == WebView::AutocompleteSuggestionSource::Bookmark)
                row.detail += "   ·   " + qstring_from_ak_string(*suggestion.subtitle).left(160);
            row.address = address.release_value();
            m_items.append(AK::move(row));
            if (m_items.size() >= 100)
                break;
        }
    }

    void search(bool first)
    {
        if (!m_window || m_done)
            return;
        m_results->clear();
        m_items.clear();
        m_open->setEnabled(false);
        auto query = ak_string_from_qstring(m_query->text().trimmed());
        if (local()) {
            tabs();
        } else if (m_scope == "space") {
            spaces(query);
        } else if (query.is_empty()) {
            message("Enter a page title or website");
            return;
        } else if (m_scope == "bookmarks") {
            pages(Application::bookmarks().suggestions_for(query, 60), WebView::AutocompleteSuggestionSource::Bookmark);
        } else if (m_scope == "history") {
            message("Searching history…");
            auto& service = Application::the().autocomplete_service();
            if (!m_history.has_value()) {
                m_history = service.register_client([self = QPointer<QuickFind>(this)](auto version, auto results) {
                    if (!self || !self->m_window || self->m_done || version != self->m_generation)
                        return;
                    self->pages(results, WebView::AutocompleteSuggestionSource::History);
                    self->rank(false);
                });
            }
            service.query(*m_history, m_generation, AK::move(query), 60);
            return;
        }
        rank(first);
    }

    void message(QString const& text)
    {
        m_empty->setText(text);
        m_status->clear();
        m_empty->show();
        m_results->hide();
        m_open->setEnabled(false);
    }

    void rank(bool first)
    {
        JsonArray choices;
        for (auto const& item : m_items) {
            JsonObject data;
            data.set("title"sv, ak_string_from_qstring(item.title));
            data.set("detail"sv, ak_string_from_qstring(item.detail));
            data.set("number"sv, item.number);
            data.set("recent"sv, item.recent);
            choices.must_append(AK::move(data));
        }
        JsonObject request;
        request.set("private"sv, m_window->is_private() == WebView::IsPrivate::Yes);
        request.set("scope"sv, ak_string_from_qstring(m_scope));
        request.set("query"sv, ak_string_from_qstring(m_query->text()));
        request.set("items"sv, AK::move(choices));
        auto response = Epoch::answer("bar:lookup:rank"sv, AK::move(request));
        if (!response.has_value() || !response->is_object() || !response->as_object().has_array("rows"sv)) {
            message("Search is unavailable");
            return;
        }
        auto const& state = response->as_object();
        auto kind = local() ? QStringLiteral("tab") : m_scope;
        for (auto const& index : state.get_array("rows"sv)->values()) {
            auto i = index.get_integer<size_t>().value_or(m_items.size());
            if (i >= m_items.size())
                continue;
            auto const& match = m_items[i];
            auto* row = new QListWidgetItem(match.title.isEmpty() ? match.detail : match.title, m_results);
            row->setData(Recall::Kind, kind);
            row->setData(Recall::Identifier, static_cast<int>(i));
            row->setData(Recall::Detail, match.title.isEmpty() ? QString {} : match.detail);
            row->setData(Recall::Timestamp, match.badge);
            row->setData(Qt::AccessibleDescriptionRole, match.detail);
        }
        if (!m_results->count()) {
            message(local() ? "No matching tabs in this window" : "No matches. Try fewer words.");
            return;
        }
        m_empty->hide();
        m_results->setEnabled(true);
        m_results->show();
        m_results->setCurrentRow(0);
        auto n = state.get_integer<int>("count"sv).value_or(0);
        m_status->setText(n == 1 ? "1 match" : n > m_results->count() ? QString("First %1 of %2 matches").arg(m_results->count()).arg(n) : QString("%1 matches").arg(n));
        m_open->setEnabled(true);
        if (first && state.get_bool("select"sv).value_or(false))
            choose();
    }

    void choose()
    {
        if (m_done || !m_window || !m_open->isEnabled() || !m_results->currentItem())
            return;
        if (!m_source || m_window->current_tab() != m_source || m_source->url() != m_address) {
            message("The current tab changed. Open the search again.");
            return;
        }
        auto i = m_results->currentItem()->data(Recall::Identifier).toUInt();
        if (i >= m_items.size())
            return;
        auto const& item = m_items[i];
        if (local()) {
            auto* target = item.tab.data();
            if (!target || m_window->tab_index(target) < 0 || !item.address.has_value() || target->url() != *item.address) {
                message("That tab changed. Edit your search to refresh the list.");
                return;
            }
            if (m_scope == "split") {
                if (auto error = epoch_split_action(*m_source, "join"sv, target); !error.isEmpty()) {
                    message(error);
                    return;
                }
            } else {
                m_window->activate_tab(m_window->tab_index(target));
            }
        } else if (m_scope == "space") {
            auto opened = Epoch::answer("spaces:open"sv, item.space);
            if (!opened.has_value() || !opened->is_object() || !opened->as_object().has_object("space"sv)
                || !open_epoch_space(*opened->as_object().get_object("space"sv), ShowWindow::Yes)) {
                message("That space changed. Edit your search to refresh the list.");
                return;
            }
        } else if (item.address.has_value()) {
            if (!m_window->activate_tab_with_url(*item.address, URL::ExcludeFragment::No))
                m_window->new_tab_from_url(*item.address, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        } else {
            return;
        }
        m_done = true;
        if (isVisible())
            accept();
        else
            deleteLater();
    }

    QPointer<BrowserWindow> m_window;
    QPointer<Tab> m_source;
    URL::URL m_address;
    QString m_scope;
    QLineEdit* m_query {};
    QListWidget* m_results {};
    QLabel* m_empty {};
    QLabel* m_status {};
    QPushButton* m_open {};
    QTimer m_delay;
    u64 m_generation { 1 };
    Optional<WebView::AutocompleteService::ClientID> m_history;
    Vector<Match> m_items;
    bool m_done { false };
};

}

void show_epoch_quick_find(WebContentView& view, StringView input)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    JsonObject request;
    request.set("private"sv, window->is_private() == WebView::IsPrivate::Yes);
    request.set("input"sv, MUST(String::from_utf8(input)));
    auto response = Epoch::answer("bar:lookup:request"sv, AK::move(request));
    if (!response.has_value() || !response->is_object()) {
        show_epoch_notice(view, "Search is unavailable");
        return;
    }
    auto const& command = response->as_object();
    if (auto error = command.get_string("error"sv); error.has_value()) {
        show_epoch_notice(view, qstring_from_ak_string(*error));
        return;
    }
    if (auto* previous = window->findChild<QDialog*>("epochQuickFind"); previous && previous->isVisible())
        previous->close();
    if (command.has("edit"sv)) {
        if (window->is_private() == WebView::IsPrivate::Yes)
            return;
        auto action = command;
        action.set("revision"sv, ak_string_from_qstring(window->property("epochSpaceRevision").toString()));
        auto result = Epoch::answer("spaces:prepareEditor"sv, AK::move(action));
        if (!result.has_value() || !result->is_object())
            return show_epoch_notice(view, "Open Spaces to edit this window");
        auto const& editor = result->as_object();
        auto ticket = editor.get_string("ticket"sv);
        if (!ticket.has_value())
            return show_epoch_notice(view, qstring_from_ak_string(editor.get_string("message"sv).value_or("Open Spaces to edit this window"_string)));
        auto address = URL::Parser::basic_parse(MUST(String::formatted("about:spaces#editor={}", *ticket)));
        if (address.has_value())
            window->new_tab_from_url(address.release_value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        return;
    }
    auto* dialog = new QuickFind(*window, command);
    dialog->open_search();
}

}
