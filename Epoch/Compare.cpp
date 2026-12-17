/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Compare.h>
#include <Epoch/CompareBridge.h>
#include <Epoch/Looks.h>
#include <Epoch/Selection/Plan.h>
#include <Epoch/Spaces.h>
#include <Epoch/TabGroups.h>
#include <LibCore/Promise.h>
#include <LibURL/Parser.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QPointer>
#include <QTimer>

namespace Ladybird {

static bool available(Tab& tab)
{
    // Do not call view() on a discarded or deferred tab.
    return tab.is_loaded() && !tab.view().is_loading() && tab.view().is_private() == WebView::IsPrivate::No
        && !tab.view().tab_indicator_visible(WebView::TabIndicator::UsingCamera)
        && !tab.view().tab_indicator_visible(WebView::TabIndicator::UsingMicrophone)
        && tab.url().scheme().is_one_of("http"sv, "https"sv) && !tab.url().includes_credentials();
}

static JsonObject comparison_row(Tab& tab)
{
    JsonObject row;
    row.set("view"sv, tab.view().view_id());
    row.set("url"sv, tab.url().serialize());
    row.set("title"sv, ak_string_from_qstring(tab.title().left(400)));
    return row;
}

void Selection::compare(BrowserWindow& window, Tabs const& selected)
{
    if (window.is_private() != WebView::IsPrivate::No)
        return;
    JsonArray rows;
    for (auto const& tab : selected) {
        if (!tab || window.tab_index(tab) < 0 || !available(*tab) || tab->url().serialize().bytes().size() > 4096)
            return show_epoch_notice(window.view(), "Wait for the selected web pages to finish loading.");
        rows.must_append(comparison_row(*tab));
    }
    // Keep the offer on this exact Tab. Never serialize it into an address,
    // the session database or a profile-wide pending selection.
    auto& receiver = window.new_tab_from_url(URL::Parser::basic_parse("about:compare"sv).value(), Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab());
    receiver.setProperty("epochCompareOffer", qbytearray_from_ak_string(rows.serialized()));
    QTimer::singleShot(15000, &receiver, [&receiver] { receiver.setProperty("epochCompareOffer", {}); });
}

JsonObject comparison_candidates(BrowserWindow& window, IncludeCurrent include)
{
    JsonArray tabs;
    size_t omitted = 0;
    if (window.is_private() == WebView::IsPrivate::No) {
        HashMap<int, String> labels;
        if (include == IncludeCurrent::Yes) {
            auto groups = epoch_group_slots(window);
            for (auto const& group : groups.values()) {
                auto name = group.as_object().get_string("name"sv).value_or(String {});
                if (auto members = group.as_object().get_array("slots"sv); members.has_value()) {
                    for (auto const& slot : members->values())
                        labels.set(slot.as_integer<int>(), name);
                }
            }
        }
        for (int i = 0; i < window.tab_count(); ++i) {
            auto* tab = window.tab_at(i);
            if (include == IncludeCurrent::No && tab == window.current_tab())
                continue;
            if (tabs.size() >= 256 || !available(*tab) || tab->url().serialize().bytes().size() > 4096) {
                ++omitted;
                continue;
            }
            auto row = comparison_row(*tab);
            if (include == IncludeCurrent::Yes) {
                row.set("current"sv, tab == window.current_tab());
                row.set("group"sv, labels.get(i).value_or(String {}));
            }
            tabs.must_append(move(row));
        }
    }
    JsonObject result;
    result.set("tabs"sv, move(tabs));
    result.set("omitted"sv, omitted);
    return result;
}

Tab* comparison_tab(BrowserWindow& window, JsonObject const& next, IncludeCurrent include)
{
    if (window.is_private() == WebView::IsPrivate::Yes)
        return nullptr;
    auto view = next.get_integer<u64>("view"sv);
    for (int i = 0; i < window.tab_count(); ++i) {
        auto* tab = window.tab_at(i);
        if ((include == IncludeCurrent::No && tab == window.current_tab()) || !tab->is_loaded() || view != tab->view().view_id())
            continue;
        if (!available(*tab) || tab->url().serialize() != next.get_string("url"sv)
            || ak_string_from_qstring(tab->title().left(400)) != next.get_string("title"sv))
            return nullptr;
        return tab;
    }
    return nullptr;
}

class ComparePage final : public ThemedPage
    , public Epoch::CompareBridge {
public:
    ComparePage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Epoch::CompareBridge(id, is_private == WebView::IsPrivate::Yes)
    {
        m_timer.setSingleShot(true);
        QObject::connect(&m_timer, &QTimer::timeout, &m_timer, [this] {
            auto step = move(m_reading);
            failed(step, "This tab took too long to respond. Choose another tab or retry."_string);
        });
    }

    virtual void received_epoch_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }
    virtual Optional<JsonObject> window_tabs() override
    {
        if (auto* window = regular_window_for_epoch_page(web_ui_id()))
            return comparison_candidates(*window);
        return {};
    }
    virtual Optional<JsonObject> selected_tabs() override
    {
        auto* window = regular_window_for_epoch_page(web_ui_id());
        if (!window)
            return {};
        auto* receiver = window->current_tab();
        auto bytes = receiver->property("epochCompareOffer").toByteArray();
        if (bytes.isEmpty())
            return {};
        receiver->setProperty("epochCompareOffer", {});
        auto parsed = JsonValue::from_string(StringView(bytes.constData(), static_cast<size_t>(bytes.size())));
        if (parsed.is_error() || !parsed.value().is_array())
            return {};
        for (auto const& row : parsed.value().as_array().values()) {
            if (!row.is_object() || !comparison_tab(*window, row.as_object()))
                return JsonObject {};
        }
        JsonObject offer;
        offer.set("tabs"sv, parsed.release_value());
        return offer;
    }
    virtual void read_tab(JsonObject next) override
    {
        auto step = next.get_string("step"sv).value();
        auto* window = regular_window_for_epoch_page(web_ui_id());
        auto* tab = window ? comparison_tab(*window, next) : nullptr;
        if (!tab)
            return failed(step, "The selected tabs changed. Refresh the list and try again."_string);
        QPointer<Tab> source(tab);
        QPointer<QTimer> timer(&m_timer);
        m_reading = step;
        m_timer.start(6000);
        tab->view().request_epoch_article()->when_resolved([this, timer, source, step, next = move(next)](String const& capture) mutable {
                                             if (!timer || m_reading != step)
                                                 return;
                                             timer->stop();
                                             m_reading = {};
                                             auto* window = regular_window_for_epoch_page(web_ui_id());
                                             if (!source || !window || comparison_tab(*window, next) != source.data())
                                                 return failed(step, "The selected tabs changed during comparison."_string);
                                             ready(move(next), capture);
                                         })
            .when_rejected([this, timer, step](auto const&) {
                if (!timer || m_reading != step)
                    return;
                timer->stop();
                m_reading = {};
                failed(step, "Couldn’t read this tab."_string);
            });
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

    QTimer m_timer;
    String m_reading;
};

void register_compare_page(WebUIPages& pages)
{
    pages.register_page("compare"_string, "Compare tabs"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<ComparePage>(id, is_private);
    });
}

}
