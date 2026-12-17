/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/ChatSources.h>
#include <Epoch/Compare.h>
#include <Epoch/Epoch.h>
#include <Epoch/FrameTheme.h>
#include <Epoch/Presentation.h>
#include <Epoch/Spaces.h>
#include <LibCore/Promise.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Icon.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>

#include <QDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

namespace Ladybird {
namespace {

QString field(JsonObject const& data, StringView name)
{
    return qstring_from_ak_string(data.get_string(name).value_or(String {}));
}

// The current content tab may own a Chat dock. Do not look up an arbitrary
// hidden panel in this window or assume that a sender belongs to the front tab.
BrowserWindow* source_window(u64 page)
{
    auto id = epoch_owner_view_id(page);
    auto* window = Application::the().active_window_if_any();
    if (!id.has_value() || !window || window->is_private() == WebView::IsPrivate::Yes || !window->current_tab()
        || !window->current_tab()->is_loaded() || !window->isVisible() || window->isMinimized() || epoch_presenting(window->view()))
        return nullptr;
    auto* view = &window->view();
    if (view->view_id() != *id) {
        auto* dock = window->current_tab()->findChild<QWidget*>("EpochChatDock", Qt::FindDirectChildrenOnly);
        view = dock && dock->isVisible() ? dock->findChild<WebContentView*>(QString(), Qt::FindDirectChildrenOnly) : nullptr;
    }
    if (!view || view->view_id() != *id || !view->isVisible() || view->is_private() == WebView::IsPrivate::Yes
        || view->url().scheme() != "about"sv || view->url().serialize_path() != "chat"sv)
        return nullptr;
    return window;
}

enum RowRole {
    Key = Qt::UserRole,
    Kind,
    Detail,
    Order,
};

class SourceRow final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(QStyleOptionViewItem const&, QModelIndex const&) const override { return { 120, 55 }; }

    void paint(QPainter* painter, QStyleOptionViewItem const& opt, QModelIndex const& row) const override
    {
        auto const& c = Theme::panel();
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        auto rect = opt.rect.adjusted(0, 1, 0, -1);
        auto active = opt.state.testFlag(QStyle::State_Selected) || opt.state.testFlag(QStyle::State_MouseOver);
        auto n = row.data(Order).toInt();
        auto accent = Theme::accent();
        auto tint = accent;
        tint.setAlpha(23);
        painter->setBrush(n ? tint : active ? c.control
                                            : QColor(Qt::transparent));
        painter->setPen(opt.state.testFlag(QStyle::State_HasFocus) ? QPen(Theme::focus_edge()) : QPen(Qt::NoPen));
        painter->drawRoundedRect(rect.adjusted(1, 1, -1, -1), 9, 9);
        auto kind = row.data(Kind).toString();
        auto glyph = kind == "tab" ? ChromeIcon::Globe : kind == "note" ? ChromeIcon::Document
                                                                        : ChromeIcon::Bookmarks;
        auto y = rect.center().y();
        auto icon = QRect(rect.left() + 10, y - 15, 30, 30);
        painter->setBrush(c.control);
        painter->setPen(Qt::NoPen);
        painter->drawRoundedRect(icon, 8, 8);
        create_chrome_icon(glyph, c.body).paint(painter, icon.adjusted(7, 7, -7, -7));

        auto draw = [&](QString const& text, int offset, int size, QFont::Weight weight, QColor color) {
            auto font = opt.font;
            font.setPixelSize(size);
            font.setWeight(weight);
            painter->setFont(font);
            painter->setPen(color);
            QRect line(rect.x() + 51, y + offset, rect.width() - 98, 19);
            painter->drawText(line, Qt::AlignVCenter | Qt::AlignLeft, QFontMetrics(font).elidedText(text, Qt::ElideRight, line.width()));
        };
        draw(row.data().toString(), -19, 14, QFont::DemiBold, c.text);
        draw(row.data(Detail).toString(), 0, 12, QFont::Normal, c.muted);
        QRect badge(rect.right() - 32, y - 10, 20, 20);
        painter->setPen(n ? QPen(Qt::NoPen) : QPen(c.muted, 1));
        painter->setBrush(n ? Theme::accent_fill() : QColor(Qt::transparent));
        painter->drawEllipse(badge);
        if (n) {
            auto font = opt.font;
            font.setWeight(QFont::Bold);
            font.setPixelSize(12);
            painter->setFont(font);
            painter->setPen(Qt::white);
            painter->drawText(badge, Qt::AlignCenter, QString::number(n));
        }
        painter->restore();
    }
};

class ChatSources final : public QDialog {
public:
    ChatSources(BrowserWindow& host, u64 page, u64 owner)
        : QDialog(&host)
        , m_window(&host)
        , m_page(page)
        , m_owner(owner)
    {
        setObjectName("epochChatSources");
        setAttribute(Qt::WA_DeleteOnClose);
        if (host.testAttribute(Qt::WA_DontShowOnScreen))
            setAttribute(Qt::WA_DontShowOnScreen);
        setWindowTitle("Choose sources");
        setMinimumSize(420, 400);
        resize(qMin(574, screen()->availableGeometry().width() - 48), qMin(582, screen()->availableGeometry().height() - 70));

        auto* col = new QVBoxLayout(this);
        col->setContentsMargins(21, 19, 21, 17);
        col->setSpacing(10);
        auto* title = new QLabel("Choose sources");
        title->setObjectName("sourceTitle");
        col->addWidget(title);
        auto* sub = new QLabel("Pick up to six. You’ll review the text before sharing it with Chat.");
        sub->setWordWrap(true);
        sub->setObjectName("sourceHelp");
        col->addWidget(sub);
        m_search = new QLineEdit;
        m_search->setObjectName("sourceSearch");
        m_search->setPlaceholderText("Find a tab, group, note or saved article");
        m_search->setClearButtonEnabled(true);
        m_search->setMaxLength(120);
        m_search->addAction(create_chrome_icon(ChromeIcon::Search, Theme::panel().muted), QLineEdit::LeadingPosition);
        m_search->installEventFilter(this);
        connect(m_search, &QLineEdit::textChanged, this, [this] {
            if (m_ready)
                m_filter.start(65);
        });
        col->addWidget(m_search);
        auto* categories = new QHBoxLayout;
        categories->setSpacing(4);
        auto category = [&](QString name, QString kind) {
            auto* control = new QPushButton(name);
            control->setObjectName("source_" + kind);
            control->setAutoDefault(false);
            control->setCheckable(true);
            control->setAutoExclusive(true);
            control->setChecked(kind == "all");
            connect(control, &QPushButton::clicked, this, [this, kind] {
                m_kind = kind;
                filter();
            });
            categories->addWidget(control);
            m_categories.append(control);
        };
        category("All", "all");
        category("Tabs", "tab");
        category("Notes", "note");
        category("Reading", "reading");
        categories->addStretch();
        m_clear = new QPushButton("Clear");
        m_clear->setObjectName("clearSources");
        m_clear->setAutoDefault(false);
        connect(m_clear, &QPushButton::clicked, this, [this] {
            m_picks.clear();
            update_selection();
        });
        categories->addWidget(m_clear);
        col->addLayout(categories);

        m_rows = new QListWidget;
        m_rows->setObjectName("chatSourceRows");
        m_rows->setFrameShape(QFrame::NoFrame);
        m_rows->setItemDelegate(new SourceRow(m_rows));
        m_rows->setMouseTracking(true);
        m_rows->setUniformItemSizes(true);
        m_rows->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_rows->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        m_rows->installEventFilter(this);
        connect(m_rows, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { toggle(item); });
        col->addWidget(m_rows, 1);
        m_empty = new QLabel("Loading local sources…");
        m_empty->setAlignment(Qt::AlignCenter);
        m_empty->setWordWrap(true);
        col->addWidget(m_empty, 1);
        m_rows->hide();

        auto* footer = new QHBoxLayout;
        m_count = new QLabel;
        m_count->setTextFormat(Qt::PlainText);
        m_count->setObjectName("sourceCount");
        m_count->setWordWrap(true);
        footer->addWidget(m_count, 1);
        auto* cancel = new QPushButton("Cancel");
        cancel->setAutoDefault(false);
        connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
        footer->addWidget(cancel);
        m_review = new QPushButton("Review text");
        m_review->setObjectName("reviewSources");
        m_review->setAutoDefault(false);
        connect(m_review, &QPushButton::clicked, this, [this] { review(); });
        footer->addWidget(m_review);
        col->addLayout(footer);
        style_picker();
        ready(false);
        m_poll.setSingleShot(true);
        m_filter.setSingleShot(true);
        m_timeout.setSingleShot(true);
        connect(&m_poll, &QTimer::timeout, this, [this] {
            // Polling a completed read installs the one-use context. Cancel an
            // abandoned job before it can replace the document's attachment.
            if (!valid())
                return reject();
            receive(call("chat:sourcePoll"sv, search()));
        });
        connect(&m_filter, &QTimer::timeout, this, [this] { filter(); });
        connect(&m_timeout, &QTimer::timeout, this, [this] { fail("The source took too long to respond. Choose again."); });
        QTimer::singleShot(0, this, [this] { start(); });
    }

    ~ChatSources() override { cancel_job(); }
    JsonObject take_preview() { return AK::move(m_preview); }

private:
    void style_picker()
    {
        auto const& c = Theme::panel();
        setStyleSheet(QStringLiteral(R"CSS(
          QDialog#epochChatSources { background:%1; }
          QLabel, QLineEdit, QPushButton, QListWidget { font-size:13px; color:%2; }
          QLabel#sourceTitle { font-size:20px; font-weight:650; }
          QLabel#sourceHelp, QLabel#sourceCount { color:%3; font-size:12px; }
          QLineEdit { background:%4; padding:8px; border:1px solid %5; border-radius:9px; }
          QLineEdit:focus { border-color:%6; }
          QPushButton { background:transparent; min-height:18px; padding:6px 10px; border-radius:8px; border:0; }
          QPushButton:hover, QPushButton:focus { background:%7; }
          QPushButton:checked { background:%8; font-weight:600; }
          QPushButton#reviewSources { color:white; background:%6; font-weight:600; padding:8px 14px; }
          QPushButton:disabled, QPushButton#reviewSources:disabled {background:%7; color:%3;}
          QListWidget { background:transparent; border:0; outline:none; }
        )CSS")
                .arg(c.surface.name(), c.text.name(), c.muted.name(), c.page.name(), c.edge.name(QColor::HexArgb),
                    Theme::accent_fill().name(), c.control.name(QColor::HexArgb), c.pressed.name(QColor::HexArgb)));
    }

    bool eventFilter(QObject* who, QEvent* e) override
    {
        if (m_ready && e->type() == QEvent::KeyPress) {
            auto* key = static_cast<QKeyEvent*>(e);
            if ((who == m_rows && key->key() == Qt::Key_Space) || key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (m_filter.isActive())
                    filter();
                if (key->modifiers() == Qt::ControlModifier)
                    review();
                else if (!key->isAutoRepeat())
                    toggle(m_rows->currentItem());
                return true;
            }
            if (who == m_search && key->key() == Qt::Key_Down) {
                if (m_filter.isActive())
                    filter();
                m_rows->setFocus();
                return true;
            }
        }
        return QDialog::eventFilter(who, e);
    }

    void ready(bool enabled)
    {
        m_ready = enabled;
        m_rows->setEnabled(enabled);
        m_search->setEnabled(enabled);
        for (auto* category : m_categories)
            category->setEnabled(enabled);
        m_clear->setEnabled(enabled && !m_picks.isEmpty());
        m_review->setEnabled(enabled && !m_picks.isEmpty());
    }

    JsonObject call(StringView method, JsonObject input = {}) const
    {
        input.set("owner"sv, m_owner);
        input.set("ticket"sv, m_ticket);
        auto result = Epoch::answer(method, AK::move(input));
        if (result.has_value() && result->is_object())
            return result->as_object();
        return {};
    }

    bool valid() const
    {
        return !m_finished && isVisible() && m_window && source_window(m_page) == m_window;
    }

    void cancel_job()
    {
        ++m_epoch;
        m_timeout.stop();
        m_poll.stop();
        m_filter.stop();
        if (!m_ticket.is_empty()) {
            (void)call("chat:sourceCancel"sv);
            m_ticket = {};
        }
    }

    void done(int status) override
    {
        m_finished = true;
        cancel_job();
        QDialog::done(status);
    }

    void start()
    {
        if (!valid())
            return reject();
        auto input = comparison_candidates(*m_window, IncludeCurrent::Yes);
        input.set("private"sv, false);
        auto reply = call("chat:sourceStart"sv, AK::move(input));
        m_ticket = reply.get_string("ticket"sv).value_or(String {});
        m_timeout.start(12000);
        receive(AK::move(reply));
    }

    void fail(QString const& error)
    {
        cancel_job();
        ready(false);
        m_count->setText(error.isEmpty() ? QStringLiteral("Reopen the picker to try again.") : error);
    }

    JsonObject search() const
    {
        JsonObject query;
        query.set("kind"sv, ak_string_from_qstring(m_kind));
        query.set("query"sv, ak_string_from_qstring(m_search->text()));
        return query;
    }

    void filter()
    {
        m_filter.stop();
        if (m_ready)
            receive(call("chat:sourceFind"sv, search()));
    }

    void receive(JsonObject reply)
    {
        if (m_finished || !isVisible())
            return;
        if (reply.get_bool("ok"sv) != true)
            return fail(field(reply, "message"sv));
        if (reply.get_bool("pending"sv) == true) {
            m_poll.start(18);
            return;
        }
        m_timeout.stop();
        if (auto rows = reply.get_array("rows"sv); rows.has_value()) {
            auto initial = !m_ready;
            m_partial = reply.get_bool("partial"sv).value_or(false);
            m_limit = reply.get_u32("max"sv).value_or(0);
            m_rows->clear();
            for (auto const& row : rows->values()) {
                auto const& info = row.as_object();
                auto* item = new QListWidgetItem(field(info, "title"sv), m_rows);
                item->setData(Key, field(info, "key"sv));
                item->setData(Kind, field(info, "kind"sv));
                item->setData(Detail, field(info, "detail"sv));
                item->setData(Qt::AccessibleDescriptionRole, item->data(Detail));
            }
            m_rows->setVisible(!rows->is_empty());
            m_empty->setText(m_search->text().isEmpty() ? QStringLiteral("No sources here yet. Open a web page or save a note.") : QStringLiteral("No matches. Try another title or group."));
            m_empty->setVisible(rows->is_empty());
            if (!rows->is_empty())
                m_rows->setCurrentRow(0);
            ready(true);
            update_selection();
            if (initial)
                m_search->setFocus();
            return;
        }
        if (!valid()) {
            if (auto context = reply.get_object("context"sv); context.has_value()) {
                JsonObject discard;
                discard.set("id"sv, context->get_string("id"sv).value_or(String {}));
                (void)call("chat:discard"sv, AK::move(discard));
            }
            return reject();
        }
        if (auto next = reply.get_object("next"sv); next.has_value())
            return read(*next);
        if (!reply.get_object("context"sv).has_value())
            return fail({});
        m_ticket = {};
        m_preview = AK::move(reply);
        accept();
    }

    void update_selection()
    {
        auto total = m_picks.size();
        for (int i = 0; i < m_rows->count(); ++i) {
            auto* row = m_rows->item(i);
            auto order = m_picks.indexOf(row->data(Key).toString()) + 1;
            row->setData(Order, order);
            row->setData(Qt::AccessibleTextRole, order ? QString("%1, selected %2").arg(row->text()).arg(order) : row->text());
        }
        m_count->setText(total ? QString("%1 of %2 selected").arg(total).arg(m_limit)
                : m_partial    ? QStringLiteral("Showing recent sources")
                               : QStringLiteral("Only loaded tabs appear"));
        m_review->setEnabled(total && m_ready);
        m_clear->setEnabled(total && m_ready);
    }

    void toggle(QListWidgetItem* item)
    {
        if (!m_ready || !item)
            return;
        auto key = item->data(Key).toString();
        if (!m_picks.removeOne(key)) {
            if (m_picks.size() >= m_limit)
                return m_count->setText(QString("Choose up to %1 sources").arg(m_limit));
            m_picks.append(key);
        }
        update_selection();
    }

    void review()
    {
        if (!m_ready || m_picks.isEmpty())
            return;
        if (!valid())
            return reject();
        m_filter.stop();
        ready(false);
        m_count->setText("Preparing your preview…");
        m_timeout.start(12000);
        JsonArray picks;
        for (auto const& key : m_picks)
            picks.must_append(ak_string_from_qstring(key));
        JsonObject input;
        input.set("keys"sv, AK::move(picks));
        receive(call("chat:sourceChoose"sv, AK::move(input)));
    }

    void read(JsonObject next)
    {
        auto* tab = comparison_tab(*m_window, next, IncludeCurrent::Yes);
        if (!tab)
            return fail("A selected tab changed. Choose your sources again.");
        auto epoch = ++m_epoch;
        m_timeout.start(8000);
        auto promise = tab->view().request_epoch_article();
        auto guard = QPointer<ChatSources>(this);
        auto pid = tab->view().web_content_pid();
        promise->when_resolved([guard, epoch, pid, source = QPointer<Tab>(tab), next = AK::move(next)](String const& raw) mutable {
            if (!guard || guard->m_epoch != epoch)
                return;
            if (!guard->valid())
                return guard->reject();
            if (!source || comparison_tab(*guard->m_window, next, IncludeCurrent::Yes) != source || source->view().web_content_pid() != pid)
                return guard->fail("A selected tab changed. Choose your sources again.");
            next.set("capture"sv, raw);
            guard->receive(guard->call("chat:sourceRead"sv, AK::move(next)));
        });
        promise->when_rejected([guard, epoch](Error const&) {
            if (guard && guard->m_epoch == epoch)
                guard->fail("Couldn’t read this tab.");
        });
    }

    QPointer<BrowserWindow> m_window;
    u64 m_page;
    u64 m_owner;
    u64 m_epoch { 0 };
    int m_limit { 0 };
    bool m_finished { false };
    bool m_ready { false };
    bool m_partial { false };
    JsonObject m_preview;
    String m_ticket;
    QString m_kind { "all" };
    QStringList m_picks;
    QTimer m_timeout;
    QTimer m_poll;
    QTimer m_filter;
    QLineEdit* m_search {};
    QListWidget* m_rows {};
    QLabel* m_count {};
    QLabel* m_empty {};
    QList<QPushButton*> m_categories;
    QPushButton* m_clear {};
    QPushButton* m_review {};
};

}

QDialog* create_chat_source_picker(u64 page, u64 owner)
{
    auto* window = source_window(page);
    if (!window)
        return nullptr;
    return new ChatSources(*window, page, owner);
}

JsonObject take_chat_source_preview(QDialog& dialog)
{
    return static_cast<ChatSources&>(dialog).take_preview();
}

}
