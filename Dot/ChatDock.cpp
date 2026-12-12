/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <Dot/BrowserTools.h>
#include <Dot/ChatDock.h>
#include <Dot/Dot.h>
#include <Dot/Focus.h>
#include <Dot/Presentation.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/HTML/WebViewHints.h>
#include <UI/Qt/WebContentView.h>

#include <QBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QToolButton>
#include <QWidget>

namespace Ladybird {

// A second Ladybird view created on demand, in this tab only. It has no opener relationship
// to the source site. The only text crossing over is a Rust-owned, expiring attachment.
class ChatDock final : public QWidget {
public:
    ChatDock(QBoxLayout& row, WebContentView& source)
        : QWidget(row.parentWidget())
        , m_source(&source)
    {
        setObjectName(QStringLiteral("DotChatDock"));
        setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(&source, &QObject::destroyed, this, &QWidget::close);
        setMinimumWidth(344);
        setMaximumWidth(525);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(1, 0, 0, 0);
        layout->setSpacing(0);
        auto* header = new QHBoxLayout;
        header->setContentsMargins(14, 6, 9, 6);
        header->setSpacing(5);
        auto* title = new QLabel(QStringLiteral("Chat"), this);
        auto font = title->font();
        font.setWeight(QFont::DemiBold);
        title->setFont(font);
        header->addWidget(title, 1);
        auto button = [this, header](QString text, QString tooltip, auto action) {
            auto* control = new QToolButton(this);
            control->setText(text);
            control->setAccessibleName(tooltip);
            control->setToolTip(tooltip);
            control->setAutoRaise(true);
            QObject::connect(control, &QToolButton::clicked, this, AK::move(action));
            header->addWidget(control);
        };
        button(QStringLiteral("Attach page"), QStringLiteral("Review text from this page"), [this] {
            if (m_source)
                ask_about_page(*m_source, false);
        });
        button(QStringLiteral("↗"), QStringLiteral("Open chat in a tab"), [this] {
            if (!m_source)
                return;
            auto url = m_view->url();
            if (is_chat(url)) {
                url.set_fragment({});
                if (url.query().has_value() && url.query()->starts_with("panel=1&"sv)) {
                    auto query = MUST(String::from_utf8(url.query()->substring_view(8)));
                    url.set_query(query);
                } else if (url.query() == "panel=1"sv) {
                    url.set_query({});
                }
                m_source->open_url_in_new_tab(url, Web::HTML::ActivateTab::Yes);
            } else {
                m_source->open_url_in_new_tab(URL::URL::about("chat"sv), Web::HTML::ActivateTab::Yes);
            }
        });
        button(QStringLiteral("×"), QStringLiteral("Close chat"), [this] { close(); });
        layout->addLayout(header);
        m_view = new WebContentView(this);
        m_view->setAcceptDrops(false);
        m_view->set_window_position({ window()->x(), window()->y() });
        m_view->set_window_size({ window()->width(), window()->height() });
        m_view->on_open_new_view = [this](auto activate, Web::HTML::WebViewHints hints, u64 id) {
            if (m_source && m_source->on_open_new_view)
                m_source->on_open_new_view(activate, AK::move(hints), id);
        };
        m_view->on_close = [this] { close(); };
        m_view->on_url_change = [this](URL::URL const& url) {
            if (url != URL::URL::about("blank"sv) && !is_chat(url))
                close();
        };
        layout->addWidget(m_view, 1);
        row.setDirection(QBoxLayout::LeftToRight);
        row.setStretch(0, 7);
        row.addWidget(this, 4);
        m_subscription = Dot::register_page_sender([this](auto const&, JsonValue const& event) {
            if (event.is_object() && event.as_object().get_string("event"sv) == "chat:enabled"sv
                && !event.as_object().get_object("data"sv).value_or(JsonObject {}).get_bool("enabled"sv).value_or(false))
                close();
        });
        show();
    }

    virtual ~ChatDock() override { Dot::unregister_page_sender(m_subscription); }

    void open(URL::URL const& url)
    {
        // Updating just the fragment leaves the current conversation and draft in place.
        auto current = m_view->url();
        if (m_opened && is_chat(current) && url.fragment().has_value()) {
            current.set_fragment(url.fragment());
            m_view->load(current);
        } else if (!m_opened || url.fragment().has_value()) {
            m_view->load(url);
        }
        m_opened = true;
        m_view->setFocus();
    }

    static ChatDock* find(QWidget* tab)
    {
        if (!tab)
            return nullptr;
        return static_cast<ChatDock*>(tab->findChild<QWidget*>(QStringLiteral("DotChatDock"), Qt::FindDirectChildrenOnly));
    }

private:
    static bool is_chat(URL::URL const& url)
    {
        return url.scheme() == "about"sv && url.serialize_path() == "chat"sv;
    }

    QPointer<WebContentView> m_source;
    WebContentView* m_view { nullptr };
    u64 m_subscription { 0 };
    bool m_opened { false };
};

void open_chat_dock(WebContentView& source, StringView context, bool summary)
{
    if (source.is_private() == WebView::IsPrivate::Yes || dot_presenting(source))
        return;
    auto* tab = source.parentWidget();
    auto* row = tab ? qobject_cast<QBoxLayout*>(tab->layout()) : nullptr;
    auto* panel = ChatDock::find(tab);
    bool embed = row && row->indexOf(&source) == 0 && !Focus::hides_chat(source) && (panel || tab->width() >= 810);
    auto address = MUST(String::formatted("about:chat{}{}{}{}", embed ? "?panel=1"sv : ""sv,
        context.is_empty() ? ""sv : "#context="sv, context, summary ? "&summary=1"sv : ""sv));
    auto url = URL::Parser::basic_parse(address);
    if (!url.has_value())
        return;
    if (!embed) {
        source.open_url_in_new_tab(*url, Web::HTML::ActivateTab::Yes);
        return;
    }
    if (!panel)
        panel = new ChatDock(*row, source);
    panel->open(*url);
}

void toggle_chat_dock(WebContentView& source)
{
    if (dot_presenting(source))
        return;
    if (Focus::hides_chat(source))
        return show_dot_notice(source, "Chat panels are hidden during focus");
    if (auto* panel = ChatDock::find(source.parentWidget())) {
        panel->close();
        return;
    }
    open_chat_dock(source);
}

}
