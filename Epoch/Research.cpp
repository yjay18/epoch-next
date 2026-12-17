/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Compare.h>
#include <Epoch/Research.h>
#include <Epoch/ResearchBridge.h>
#include <Epoch/Spaces.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Tab.h>
#include <Epoch/Looks.h>

#include <QPointer>
#include <QTimer>

namespace Ladybird {

void open_epoch_research(WebContentView& view, StringView input)
{
    if (view.is_private() == WebView::IsPrivate::Yes)
        return show_epoch_notice(view, "Use a regular window for research");
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    if (!window || !window->current_tab() || &window->view() != &view)
        return;
    JsonObject fields;
    if (input.length() > 2048)
        return show_epoch_notice(view, "Open /do to write a shorter question");
    fields.set("input"sv, MUST(String::from_utf8(input)));
    auto draft = Epoch::answer("research:draft"sv, move(fields));
    if (!draft.has_value() || !draft->is_object() || !draft->as_object().get_bool("ok"sv).value_or(false))
        return show_epoch_notice(view, "Enter a research question of up to 320 characters");
    auto token = draft->as_object().get_string("id"sv);
    if (!token.has_value()) {
        auto url = URL::URL::about("research"sv);
        if (!window->activate_tab_with_url(url, URL::ExcludeFragment::Yes))
            window->new_tab_from_url(url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        return;
    }
    auto url = URL::Parser::basic_parse(MUST(String::formatted("about:research#draft={}", *token)));
    if (url.has_value())
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
}

class ResearchPage final : public ThemedPage
    , public Epoch::ResearchBridge {
public:
    ResearchPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Epoch::ResearchBridge(id, is_private == WebView::IsPrivate::Yes)
    {
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] {
            auto step = move(m_step);
            cancel_read();
            finish(move(step), {}, "timeout"_string);
        });
    }

    virtual ~ResearchPage() override { cancel_read(); }
    virtual void received_epoch_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual bool active() override { return regular_window_for_epoch_page(web_ui_id()); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }
    virtual Optional<JsonObject> window_tabs() override
    {
        if (auto* window = regular_window_for_epoch_page(web_ui_id()))
            return comparison_candidates(*window);
        return {};
    }
    virtual bool open_chat(String const& token) override
    {
        auto* window = regular_window_for_epoch_page(web_ui_id());
        auto url = URL::Parser::basic_parse(MUST(String::formatted("about:chat#context={}", token)));
        if (!window || !url.has_value())
            return false;
        window->new_tab_from_url(*url, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
        return true;
    }

    virtual void cancel_read() override
    {
        m_timer.stop();
        m_step = {};
        if (m_request.has_value()) {
            auto request = m_request.release_value();
            if (auto* hub = HubConnection::the_if_connected())
                hub->stop_request(request);
        }
    }

    virtual void read_source(JsonObject next) override
    {
        auto ticket = next.get_string("ticket"sv).value();
        m_step = move(next);
        // Return to the event loop between sources. Neither a chain of immediate
        // errors nor an in-flight reply may prevent a Pause or Stop taking effect.
        QTimer::singleShot(60, &m_timer, [this, ticket] {
            if (m_step.get_string("ticket"sv) != ticket)
                return;
            auto* window = regular_window_for_epoch_page(web_ui_id());
            if (!window)
                return suspend();
            if (m_step.get_integer<u64>("view"sv).has_value())
                read_tab(*window, ticket);
            else
                fetch_link(ticket);
        });
    }

    void complete(StringView ticket, String text, String error = {})
    {
        if (m_step.get_string("ticket"sv) != ticket)
            return;
        auto step = move(m_step);
        cancel_read();
        finish(move(step), move(text), move(error));
    }

    void read_tab(BrowserWindow& window, String ticket)
    {
        auto* tab = comparison_tab(window, m_step);
        if (!tab)
            return complete(ticket, {}, "changed"_string);
        QPointer<Tab> source(tab);
        QPointer<QTimer> timer(&m_timer);
        m_timer.start(6000);
        tab->view().request_epoch_article(true)->when_resolved([this, timer, source, ticket](String const& capture) {
                                                 if (!timer || m_step.get_string("ticket"sv) != ticket)
                                                     return;
                                                 auto* window = regular_window_for_epoch_page(web_ui_id());
                                                 if (!window)
                                                     return suspend();
                                                 if (!source || comparison_tab(*window, m_step) != source.data())
                                                     return complete(ticket, {}, "changed"_string);
                                                 complete(ticket, capture);
                                             })
            .when_rejected([this, timer, ticket](auto const&) {
                if (timer)
                    complete(ticket, {}, "changed"_string);
            });
    }

    void fetch_link(String ticket)
    {
        auto* hub = HubConnection::the_if_connected();
        if (!hub)
            return complete(ticket, {}, "network"_string);
        QPointer<QTimer> timer(&m_timer);
        m_timer.start(12000);
        m_request = hub->fetch_epoch_research(web_ui_id(), m_step.get_string("url"sv).value(),
            [this, timer, ticket](auto response) {
                if (!timer || m_step.get_string("ticket"sv) != ticket)
                    return;
                m_request.clear();
                auto code = response.response_code.value_or(0);
                if (code >= 300 && code < 400)
                    return complete(ticket, {}, "redirect"_string);
                if (code == 401 || code == 403)
                    return complete(ticket, {}, "auth"_string);
                if (code != 200 || response.had_network_error || response.body.is_empty())
                    return complete(ticket, {}, "network"_string);
                complete(ticket, String::from_utf8_with_replacement_character(response.body));
            });
    }
    QTimer m_timer;
    JsonObject m_step;
    Optional<u64> m_request;
};

void register_research_page(WebUIPages& pages)
{
    pages.register_page("research"_string, "Research"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<ResearchPage>(id, is_private);
    });
}

}
