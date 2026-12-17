/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/VideoElements.h>

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/HTMLVideoElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/PictureInPicture/PictureInPictureController.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Epoch {

static u32 video_area(Web::HTML::HTMLVideoElement& video, Web::Layout::BegunRead const& read, int width, int height, Gfx::IntPoint& center)
{
    auto* layout = video.layout_node(read);
    if (!layout || layout->visibility() != Web::CSS::Visibility::Visible)
        return 0;
    for (Web::Layout::Node const* node = layout; node; node = node->parent()) {
        auto const* style = as_if<Web::Layout::NodeWithStyle>(node);
        if (style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden))
            return 0;
    }
    auto box = video.bounding_client_rect_assuming_layout_clean();
    auto w = min(width, box.right().to_int()) - max(0, box.left().to_int());
    auto h = min(height, box.bottom().to_int()) - max(0, box.top().to_int());
    if (w <= 0 || h <= 0)
        return 0;
    center.set_x((max(0, box.left().to_int()) + w / 2) * 100ll / width);
    center.set_y((max(0, box.top().to_int()) + h / 2) * 100ll / height);
    return min(w, 32767) * min(h, 32767);
}

// Use the native media element and the same PiP controller as the video
// context menu. No page script, cross-origin frame traversal or source URLs.
void video_menu(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 16 * KiB)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->is_fully_active() || !document->body() || !document->window() || document->serialized_url().bytes().size() > 4096)
        return;
    Optional<JsonObject> target;
    auto current = document->id();
    if (command != "videos"sv) {
        auto value = JsonValue::from_string(command.substring_view(4));
        if (value.is_error() || !value.value().is_object())
            return;
        target = value.value().as_object();
        if (target->get_u64("namespace"sv) != current.namespace_id || target->get_u64("doc"sv) != current.local_id
            || target->get_string("url"sv) != document->serialized_url())
            return;
    }

    auto width = document->window()->inner_width();
    auto height = document->window()->inner_height();
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    GC::Ptr<Web::HTML::HTMLVideoElement> selected;
    JsonArray rows;
    {
        Web::Layout::ForcedReadScope read { *document };
        size_t visited = 0;
        document->body()->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
            if (++visited > 60000 || rows.size() >= 24)
                return Web::TraversalDecision::Break;
            auto* video = as_if<Web::HTML::HTMLVideoElement>(node);
            if (!video)
                return Web::TraversalDecision::Continue;
            auto id = video->unique_id().value();
            if (target.has_value() && target->get_integer<i64>("id"sv) != id)
                return Web::TraversalDecision::Continue;
            auto active = video->is_picture_in_picture_element();
            Gfx::IntPoint center;
            auto area = video_area(*video, read, width, height, center);
            if (!active && (!area || !video->can_enter_picture_in_picture()))
                return Web::TraversalDecision::Continue;
            auto asset = video->current_src().hash();
            if (target.has_value()) {
                if (target->get_integer<u32>("asset"sv) == asset && target->get_bool("active"sv) == active)
                    selected = video;
                return Web::TraversalDecision::Break;
            }
            auto seconds = video->duration();
            JsonObject row;
            row.set("id"sv, id);
            row.set("asset"sv, asset);
            row.set("active"sv, active);
            row.set("playing"sv, video->potentially_playing());
            row.set("width"sv, video->video_width());
            row.set("height"sv, video->video_height());
            row.set("seconds"sv, seconds > 0 && seconds < 8640000 ? static_cast<u32>(seconds + 0.5) : 0u);
            row.set("area"sv, area);
            if (area) {
                JsonArray position;
                position.must_append(center.x());
                position.must_append(center.y());
                row.set("position"sv, move(position));
            }
            rows.must_append(move(row));
            return Web::TraversalDecision::Continue;
        });
    }
    if (!target.has_value()) {
        JsonObject report;
        report.set("url"sv, document->serialized_url());
        report.set("namespace"sv, current.namespace_id);
        report.set("doc"sv, current.local_id);
        report.set("rows"sv, move(rows));
        output.append(report.serialized());
        return;
    }
    if (!selected)
        return;
    if (selected->is_picture_in_picture_element()) {
        page.picture_in_picture_controller().enqueue_exit(*document, nullptr);
    } else {
        Web::HTML::TemporaryExecutionContext execution_context { document->relevant_settings_object() };
        auto promise = Web::WebIDL::create_promise_for(document->relevant_settings_object());
        Web::WebIDL::mark_promise_as_handled(promise);
        // Deliver the native menu gesture only to this document, after the
        // checks above. request_picture_in_picture consumes it synchronously.
        if (!document->picture_in_picture_element())
            document->window()->notify_about_user_activation();
        selected->request_picture_in_picture(promise);
    }
    output.append("ok"sv);
}

}
