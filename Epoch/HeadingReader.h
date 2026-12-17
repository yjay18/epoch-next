/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/DocumentCheck.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/AttributeNames.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>

namespace Epoch {

// A target is a particular rendered heading in this document. Never evaluate
// a selector, page script, or HTML supplied by the UI. Recheck the text on use.
inline void read_headings(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 16 * KiB)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->body() || !document->window() || document->serialized_url().bytes().size() > 4096)
        return;

    JsonObject result;
    result.set("url"sv, document->serialized_url());
    result.set("doc"sv, document->unique_id().value());
    auto y = static_cast<i32>(document->window()->scroll_y());
    result.set("y"sv, y);
    result.set("viewport"sv, document->window()->inner_height());
    if (command.is_one_of("tile"sv, "surface"sv)) {
        // Check the document before showing its contents without collecting any page text.
        document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
        Web::Layout::ForcedReadScope read { *document };
        result.set("sensitive"sv, has_sensitive_fields(*document, read));
        output.append(result.serialized());
        return;
    }
    if (command == "position"sv) {
        // No flush or DOM walk when remembering the place at a tab switch.
        output.append(result.serialized());
        return;
    }

    Optional<JsonObject> target;
    if (command != "read"sv) {
        auto json = JsonValue::from_string(command);
        if (json.is_error() || !json.value().is_object())
            return;
        target = json.value().as_object();
        if (target->get_integer<i64>("doc"sv) != document->unique_id().value()
            || target->get_string("url"sv) != document->serialized_url())
            return;
        // A heading's reported offset is only a layout hint. An action
        // with a heading ID must still match its original visible text.
        if (auto top = target->get_integer<u32>("top"sv); top.has_value() && *top < 34000000 && !target->has("id"sv) && !target->has("text"sv)) {
            document->window()->scroll(document->window()->scroll_x(), *top, nullptr);
            output.append("ok"sv);
            return;
        }
    }

    JsonArray headings;
    GC::Ptr<Web::DOM::Element> selected;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    {
        Web::Layout::ForcedReadScope read { *document };
        size_t visited = 0;
        auto walk = [&](auto& self, Web::DOM::Node& node, size_t depth, StringBuilder* label, size_t& remaining) -> void {
            if (depth > 96)
                return;
            auto* layout = node.layout_node(read);
            if (auto* style = as_if<Web::Layout::NodeWithStyle>(layout); style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden))
                return;
            if (auto* text = as_if<Web::DOM::Text>(node)) {
                if (!label || !remaining || !layout || !layout->parent() || !layout->has_style_or_parent_with_style() || layout->parent()->visibility() != Web::CSS::Visibility::Visible)
                    return;
                auto data = text->data().utf16_view();
                auto length = min(remaining, data.length_in_code_units());
                auto fragment = data.substring_view(0, length).to_utf8(AllowLonelySurrogates::No);
                if (!fragment.is_error()) {
                    remaining -= length;
                    label->append(fragment.value());
                }
                return;
            }
            auto* element = as_if<Web::DOM::Element>(node);
            if (!element)
                return;
            auto const& tag = element->local_name();
            if (tag.is_one_of("form"sv, "textarea"sv, "input"sv, "select"sv, "button"sv, "script"sv, "style"sv, "template"sv, "noscript"sv, "svg"sv, "iframe"sv, "dialog"sv)
                || element->has_attribute(Web::HTML::AttributeNames::contenteditable)
                || element->has_attribute(Web::HTML::AttributeNames::hidden)
                || element->get_attribute("aria-hidden"_utf16_fly_string) == "true"sv)
                return;

            auto level = tag == "h1"sv ? 1 : tag == "h2"sv ? 2 : tag == "h3"sv ? 3 : 0;
            auto* style = as_if<Web::Layout::NodeWithStyle>(layout);
            auto heading = !label && level && style && style->visibility() == Web::CSS::Visibility::Visible;
            StringBuilder title;
            size_t budget = 300;
            for (auto* child = node.first_child(); child; child = child->next_sibling()) {
                if (++visited > 60000 || headings.size() >= 60 || selected || (heading && !budget))
                    break;
                self(self, *child, depth + 1, heading ? &title : label, heading ? budget : remaining);
            }
            if (!heading || title.is_empty())
                return;
            auto text = title.to_string_without_validation();
            if (text.bytes_as_string_view().trim_whitespace().is_empty())
                return;
            auto box = element->bounding_client_rect_assuming_layout_clean();
            if (box.is_empty())
                return;
            auto id = element->unique_id().value();
            if (target.has_value() && target->get_integer<i64>("id"sv) == id && target->get_string("text"sv) == text)
                selected = element;
            JsonObject entry;
            entry.set("id"sv, id);
            entry.set("level"sv, level);
            entry.set("text"sv, move(text));
            entry.set("top"sv, box.y().to_int() + y);
            headings.must_append(move(entry));
        };
        size_t none = 0;
        walk(walk, *document->body(), 0, nullptr, none);
    }

    if (target.has_value()) {
        if (!selected)
            return;
        Web::DOM::Element::ScrollIntoViewOptions options;
        options.block = Web::DOM::Element::ScrollLogicalPosition::Start;
        options.inline_ = Web::DOM::Element::ScrollLogicalPosition::Nearest;
        options.behavior = Web::DOM::Element::ScrollBehavior::Instant;
        selected->scroll_into_view(options, nullptr);
        output.append("ok"sv);
        return;
    }
    result.set("headings"sv, move(headings));
    output.append(result.serialized());
}

}
