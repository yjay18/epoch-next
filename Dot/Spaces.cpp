/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <Dot/Home.h>
#include <Dot/SessionLayout.h>
#include <Dot/Spaces.h>
#include <Dot/SpacesBridge.h>
#include <Dot/SplitView.h>
#include <Dot/TabGroups.h>
#include <LibURL/Parser.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <Dot/Looks.h>

#include <QApplication>

namespace Ladybird {

Optional<u64> dot_owner_view_id(u64 page_id)
{
    // Do not infer the sender from whichever window is frontmost. A background
    // renderer might deliver a message just as the user switches windows.
#ifdef LADYBIRD_HUB_IN_OWN_PROCESS
    auto* hub = HubConnection::the_if_connected();
    if (!hub)
        return {};
    return hub->dot_web_ui_owner(page_id);
#else
    auto* page = WebView::ApplicationWebUI::find(page_id);
    if (!page)
        return {};
    return page->owning_view_id();
#endif
}

BrowserWindow* regular_window_for_dot_page(u64 page_id)
{
    auto id = dot_owner_view_id(page_id);
    auto* window = Application::the().active_window_if_any();
    if (!id.has_value() || !window || window->is_private() == WebView::IsPrivate::Yes || !window->current_tab() || window->view().view_id() != *id)
        return nullptr;
    return window;
}

JsonObject dot_window_tabs(BrowserWindow& window)
{
    JsonArray tabs;
    if (window.is_private() == WebView::IsPrivate::No) {
        for (int i = 0; i < window.tab_count() && tabs.size() <= 512; ++i) {
            // Access the Tab, never its view. Even a discarded tab has a URL and title.
            auto* tab = window.tab_at(i);
            auto url = tab->dot_snapshot_url();
            if (!url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials())
                continue;
            auto address = url.serialize();
            if (address.bytes().size() > 4096)
                continue;
            JsonObject row;
            row.set("slot"sv, i);
            row.set("url"sv, move(address));
            row.set("title"sv, ak_string_from_qstring(tab->title().left(400)));
            row.set("pinned"sv, tab->is_pinned());
            row.set("active"sv, tab == window.current_tab());
            tabs.must_append(move(row));
        }
    }
    JsonObject result;
    result.set("tabs"sv, move(tabs));
    if (window.is_private() == WebView::IsPrivate::No) {
        result.set("splits"sv, dot_split_slots(window));
        result.set("groups"sv, dot_group_slots(window));
    }
    return result;
}

static BrowserWindow* existing_window(JsonObject const& space)
{
    auto revision = space.get_string("revision"sv);
    if (!revision.has_value() || revision->is_empty())
        return nullptr;
    auto key = qstring_from_ak_string(*revision);
    for (auto* widget : QApplication::topLevelWidgets()) {
        auto* window = qobject_cast<BrowserWindow*>(widget);
        if (window && window->is_private() == WebView::IsPrivate::No && window->current_tab()
            && !window->is_window_close_approved() && window->property("dotSpaceRevision").toString() == key)
            return window;
    }
    return nullptr;
}

static void attach_space(BrowserWindow& window, JsonObject const& space)
{
    auto label = space.get_string("name"sv).value_or(String {});
    auto color = space.get_string("color"sv).value_or(String {});
    window.setProperty("dotSpaceName", qstring_from_ak_string(label));
    window.setProperty("dotSpaceId", qstring_from_ak_string(space.get_string("id"sv).value_or(String {})));
    window.setProperty("dotSpaceColor", qstring_from_ak_string(color));
    window.setProperty("dotSpaceRevision", qstring_from_ak_string(space.get_string("revision"sv).value_or(String {})));
    dot_layout_changed(window);
}

void restore_dot_space(BrowserWindow& window, String const& revision)
{
    if (window.is_private() == WebView::IsPrivate::Yes || revision.is_empty())
        return;
    JsonObject lookup;
    lookup.set("revision"sv, revision);
    auto result = Dot::answer("spaces:identity"sv, move(lookup));
    if (!result.has_value() || !result->is_object())
        return;
    auto current = result->as_object().get_object("space"sv);
    if (current.has_value() && !existing_window(*current))
        attach_space(window, *current);
}

BrowserWindow* open_dot_space(JsonObject const& space, ShowWindow show)
{
    if (auto* live = existing_window(space)) {
        if (show == ShowWindow::Yes) {
            if (live->isMinimized())
                live->showNormal();
            live->raise();
            live->activateWindow();
        }
        return live;
    }
    auto pages = space.get_object("pages"sv);
    auto revision = space.get_string("revision"sv);
    if (!pages.has_value() || !revision.has_value())
        return nullptr;
    auto tabs = pages->get_array("tabs"sv);
    auto focus = pages->get_integer<u64>("focus"sv);
    if (!tabs.has_value() || !focus.has_value() || tabs->size() > 128)
        return nullptr;
    if (tabs->is_empty() ? *focus != 0 : *focus >= tabs->size())
        return nullptr;

    // Check every destination in Ladybird as well as Rust before creating a window.
    Vector<URL::URL> urls;
    for (auto const& tab : tabs->values()) {
        if (!tab.is_object())
            return nullptr;
        auto raw = tab.as_object().get_string("url"sv);
        if (!raw.has_value())
            return nullptr;
        auto url = URL::Parser::basic_parse(*raw);
        if (!url.has_value() || !url->scheme().is_one_of("https"sv, "http"sv) || url->includes_credentials())
            return nullptr;
        urls.append(url.release_value());
    }

    auto& app = Application::the();
    auto& window = app.new_window({ urls.is_empty() ? dot_home_address(WebView::IsPrivate::No, HomeArrival::Window) : urls[*focus] }, app.configuration_for_new_window(), BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, show);
    attach_space(window, space);
    // Insert around the chosen tab in strip order. Only its visible split partner,
    // if present, will also need a renderer.
    for (size_t i = 0; i < urls.size(); ++i) {
        auto title = qstring_from_ak_string(tabs->at(i).as_object().get_string("title"sv).value_or(String {}));
        auto& tab = i == *focus ? *window.current_tab() : window.create_deferred_tab(move(urls[i]), BrowserWindow::TabLocation::at_index(static_cast<int>(i)), title);
        if (tabs->at(i).as_object().get_bool("pinned"sv).value_or(false))
            window.pin_tab(tab);
    }
    if (auto pairs = pages->get_array("splits"sv); pairs.has_value())
        restore_dot_splits(window, *pairs, *tabs);
    if (auto groups = pages->get_array("groups"sv); groups.has_value())
        restore_dot_groups(window, *groups);
    return &window;
}

class SpacesPage final : public ThemedPage, public Dot::SpacesBridge {
public:
    SpacesPage(u64 id, WebView::IsPrivate is_private)
        : ThemedPage(id, is_private)
        , Dot::SpacesBridge(is_private == WebView::IsPrivate::Yes)
    {
    }

    virtual void received_dot_message(String const& name, JsonValue const& data) override { receive(name, data); }

private:
    virtual bool take_activation() override { return consume_user_activation(); }
    virtual void send(String const& name, JsonValue const& data) override { send_message(name, data); }
    virtual bool open_space(JsonObject const& space) override { return open_dot_space(space, ShowWindow::Yes); }
    virtual bool is_open(JsonObject const& space) override { return existing_window(space); }
    virtual void layout_changed(String const& previous, JsonObject const& space) override
    {
        JsonObject before;
        before.set("revision"sv, previous);
        if (auto* window = existing_window(before))
            attach_space(*window, space);
    }
    virtual Optional<JsonObject> window_tabs() override
    {
        if (auto* window = regular_window_for_dot_page(web_ui_id()))
            return dot_window_tabs(*window);
        return {};
    }
};

void register_spaces_page(WebUIPages& pages)
{
    pages.register_page("spaces"_string, "Spaces"_string, [](u64 id, WebView::IsPrivate is_private) -> NonnullOwnPtr<WebUIPage> {
        return make<SpacesPage>(id, is_private);
    });
}

}
