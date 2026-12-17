/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/PageRead.h>
#include <Epoch/RestyleHub.h>
#include <Hub/ConnectionFromUI.h>
#include <Hub/View.h>
#include <LibCore/Promise.h>
#include <LibWebCommon/WebView/PageInfo.h>
#include <LibWebView/CanonicalDocument.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/DiscardBlockers.h>
#include <LibWebView/PictureInPictureManager.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/ApplicationWebUI.h>

namespace Hub {

Messages::HubServer::EpochWebUiOwnerResponse ConnectionFromUI::epoch_web_ui_owner(u64 web_ui_id)
{
    if (auto* page = WebView::ApplicationWebUI::find(web_ui_id))
        return page->owning_view_id();
    return Optional<u64> {};
}

void ConnectionFromUI::epoch_request_article(u64 view_id, u64 request_id, bool with_references)
{
    auto* view = find_view(view_id);
    if (!view || !view->has_traversable() || view->is_private() == WebView::IsPrivate::Yes || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials()) {
        async_view_page_dumps(view_id, request_id, {});
        return;
    }
    Epoch::PageRead source(*view);
    auto weak = make_weak_ptr<ConnectionFromUI>();
    auto promise = view->request_internal_page_info(with_references ? WebView::PageInfoType::EpochReferences : WebView::PageInfoType::EpochArticle);
    promise->when_resolved([weak, view_id, request_id, source = move(source)](String& text) {
        if (!weak)
            return;
        auto* current = find_view(view_id);
        if (!source.matches(current) || text.bytes().size() > 2 * MiB)
            return weak->async_view_page_dumps(view_id, request_id, {});
        weak->async_view_page_dumps(view_id, request_id, text);
    });
    promise->when_rejected([weak, view_id, request_id](Error const&) {
        if (weak)
            weak->async_view_page_dumps(view_id, request_id, {});
    });
}

static bool may_snooze(View const& view)
{
    using Blocker = WebView::DiscardBlockers;
    // Apply Ladybird's checks for edits, media, capture, permissions, PiP,
    // pinned tabs and navigation. The owner can choose the foreground tab.
    auto blockers = view.discard_blockers(WebView::ViewImplementation::DiscardReason::Inactivity, MonotonicTime::now());
    blockers &= ~(Blocker::Visible | Blocker::CurrentTabOfWindow | Blocker::ChangedTitleWhileHidden
        | Blocker::ChangedFaviconWhileHidden | Blocker::MayShowNotifications);
    return blockers == Blocker::None && !view.input_method_state().is_sensitive;
}

static JsonObject video_source(View const& view)
{
    auto id = view.traversable().active_document().id();
    JsonObject result;
    result.set("url"sv, view.url().serialize());
    result.set("view"sv, view.view_id());
    result.set("namespace"sv, id.namespace_id);
    result.set("doc"sv, id.local_id);
    result.set("private"sv, view.is_private() == WebView::IsPrivate::Yes);
    result.set("capture"sv, view.is_capturing_audio() || view.is_capturing_video());
    return result;
}

void ConnectionFromUI::epoch_set_restyle_styles(Vector<String> origins, Vector<String> css_list)
{
    Epoch::set_restyle_styles(move(origins), move(css_list));
}

void ConnectionFromUI::epoch_request_page_tool(u64 view_id, u64 request_id, String expected_url, String command)
{
    auto* view = find_view(view_id);
    auto reject = [&] { async_view_page_dumps(view_id, request_id, {}); };
    if (command.is_one_of("agent:control:on"sv, "agent:control:off"sv)) {
        if (!view || view->session().is_epoch_task() || view->is_private() == WebView::IsPrivate::Yes)
            return reject();
        view->set_epoch_agent_controlled(command == "agent:control:on"sv);
        return async_view_page_dumps(view_id, request_id, R"({"ok":true})"_string);
    }
    // A task command can only name a dedicated, isolated Hub view. It is
    // never valid for a regular tab, a private window or another Epoch Next page.
    bool task = command.bytes_as_string_view().starts_with("ghost:"sv);
    bool agent = command.bytes_as_string_view().starts_with("agent:"sv);
    bool ghost_agent = agent && view && view->session().is_epoch_task();
    bool restyle = command.bytes_as_string_view().starts_with("restyle:"sv);
    if (!view || !view->has_traversable()
        || (task || ghost_agent) != view->session().is_epoch_task()
        || (agent && !ghost_agent && !view->is_epoch_agent_controlled())
        || (!task && !ghost_agent && view->is_private() == WebView::IsPrivate::Yes)
        || !view->url().scheme().is_one_of("http"sv, "https"sv) || view->url().includes_credentials()
        || view->url().serialize() != expected_url || expected_url.bytes().size() > 4096 || command.bytes().size() > (restyle ? 48 * KiB : 16 * KiB))
        return reject();
    if (ghost_agent) {
        auto parsed = JsonValue::from_string(command.bytes_as_string_view().substring_view(6));
        if (parsed.is_error() || !parsed.value().is_object())
            return reject();
        auto const& obj = parsed.value().as_object();
        if (obj.get_string("op"sv) == "submit"sv || obj.get_bool("allowSubmit"sv).value_or(false))
            return reject();
    }

    bool list = command == "videos"sv;
    bool snooze = command == "snooze"sv;
    if (snooze) {
        if (!may_snooze(*view))
            return reject();
        command = "surface"_string;
    }
    bool choose = command.bytes_as_string_view().starts_with("pip:"sv);
    auto marks = command.bytes_as_string_view().starts_with("marks:"sv) && command != "marks:clear"sv;
    // A fill carries a saved login for this regular tab. A focused password
    // field is the normal case, so the protected-read rule does not apply.
    bool login = command.bytes_as_string_view().starts_with("login:"sv);
    if (login && view->is_epoch_agent_controlled())
        return reject();
    bool restyle_apply = command.bytes_as_string_view().starts_with("restyle:apply:"sv);
    bool restyle_protected = command == "restyle:outline"sv || restyle_apply;
    bool type_dictate = false;
    if (command.bytes_as_string_view().starts_with("type:"sv)) {
        if (auto parsed = JsonValue::from_string(command.bytes_as_string_view().substring_view(5)); !parsed.is_error() && parsed.value().is_object()) {
            auto kind = parsed.value().as_object().get_string("kind"sv).value_or(String {});
            type_dictate = kind.is_one_of("dictate"sv, "dictate-check"sv);
        }
    }
    bool protected_read = task || marks || restyle_protected || command.bytes_as_string_view().starts_with("watch:"sv)
        || command.bytes_as_string_view().starts_with("captions:"sv) || command.bytes_as_string_view().starts_with("type:"sv);
    if (protected_read && (view->input_method_state().is_sensitive || view->is_capturing_audio() || view->is_capturing_video()))
        return reject();
    if ((list || choose) && (view->is_capturing_audio() || view->is_capturing_video() || view->traversable().system_visibility_state() != Web::HTML::VisibilityState::Visible))
        return reject();
    if (marks || login || restyle_apply || type_dictate) {
        // Painting, filling, restyling or dictating changes the page. Bind before enqueueing as
        // well as on reply, including a reload at the exact same address.
        auto offset = restyle_apply ? 14 : type_dictate ? 5 : 6;
        auto value = JsonValue::from_string(command.bytes_as_string_view().substring_view(offset));
        if (value.is_error() || !value.value().is_object())
            return reject();
        auto& payload = value.value().as_object();
        if (restyle_apply && !payload.get_string("css"sv).has_value())
            return reject();
        auto id = view->traversable().active_document().id();
        payload.set("namespace"sv, id.namespace_id);
        payload.set("doc"sv, id.local_id);
        payload.set("url"sv, expected_url);
        auto prefix = login ? "login"sv : restyle_apply ? "restyle:apply"sv : type_dictate ? "type"sv : "marks"sv;
        command = MUST(String::formatted("{}:{}", prefix, payload.serialized()));
    }
    bool opening = false;
    if (choose) {
        // Only a selection from the native menu can present a current ticket.
        // Never forward an arbitrary target from the UI to the page.
        JsonObject query;
        query.set("source"sv, video_source(*view));
        query.set("token"sv, MUST(command.substring_from_byte_offset(4)));
        auto target = Epoch::answer("video:choose"sv, move(query));
        if (!target.has_value() || !target->is_object())
            return reject();
        opening = target->as_object().get_bool("active"sv) == false && !WebView::PictureInPictureManager::the().document_has_open_window(view->traversable());
        command = MUST(String::formatted("pip:{}", *target));
    }

    Epoch::PageRead source(*view);
    auto weak = make_weak_ptr<ConnectionFromUI>();
    auto promise = view->request_internal_page_info(WebView::PageInfoType::EpochPageTool, command.to_byte_string());
    // The user's choice is a platform media gesture. The usual PiP window
    // request in WebContentPage still verifies and consumes that gesture.
    if (opening && !promise->is_rejected())
        view->page().give_user_activation();
    promise->when_resolved([weak, view_id, request_id, list, task, agent, ghost_agent, protected_read, snooze, login, source = move(source)](String& result) {
        if (!weak)
            return;
        auto* current = find_view(view_id);
        if (!source.matches(current) || result.bytes().size() > ((task || agent) ? 2 * MiB : 192 * KiB)
            || (snooze && !may_snooze(*current))
            || (task && !current->session().is_epoch_task())
            || (agent && !ghost_agent && !current->is_epoch_agent_controlled())
            || (ghost_agent && !current->session().is_epoch_task())
            || (protected_read && (current->input_method_state().is_sensitive || current->is_capturing_audio() || current->is_capturing_video()))
            || (login && (current->is_epoch_agent_controlled() || !result.is_one_of(R"({"filled":"both"})"sv, R"({"filled":"password"})"sv, R"({"filled":"username"})"sv, R"({"filled":"none"})"sv))))
            return weak->async_view_page_dumps(view_id, request_id, {});
        if (list) {
            auto report = JsonValue::from_string(result);
            if (report.is_error() || !report.value().is_object())
                return weak->async_view_page_dumps(view_id, request_id, {});
            JsonObject query;
            query.set("source"sv, video_source(*current));
            query.set("document"sv, report.release_value());
            auto menu = Epoch::answer("video:list"sv, move(query));
            return weak->async_view_page_dumps(view_id, request_id, menu.has_value() && menu->is_array() ? menu->serialized() : String {});
        }
        weak->async_view_page_dumps(view_id, request_id, result);
    });
    promise->when_rejected([weak, view_id, request_id](Error const&) {
        if (weak)
            weak->async_view_page_dumps(view_id, request_id, {});
    });
}

}
