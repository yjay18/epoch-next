/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/DocumentCheck.h>
#include <Epoch/Extractor/Document.h>
#include <Epoch/Watch/Elements.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>

namespace Epoch {

namespace {

using Element = Web::HTML::HTMLElement;

bool excluded(Element& element)
{
    using namespace Web::HTML;
    auto const& tag = element.local_name();
    if (tag.is_one_of("form"sv, "input"sv, "textarea"sv, "select"sv, "button"sv, "option"sv, "label"sv, "script"sv, "style"sv, "template"sv, "noscript"sv, "iframe"sv, "dialog"sv, "object"sv, "canvas"sv, "audio"sv, "video"sv)
        || element.has_attribute(AttributeNames::contenteditable)
        || element.has_attribute(AttributeNames::hidden)
        || element.has_attribute(AttributeNames::inert)
        || element.has_attribute(AttributeNames::autocomplete)
        || element.get_attribute("aria-hidden"_utf16_fly_string) == "true"sv)
        return true;
    for (auto const& key : { AttributeNames::id, AttributeNames::class_, "aria-label"_utf16_fly_string, "role"_utf16_fly_string, "data-testid"_utf16_fly_string, "data-test"_utf16_fly_string }) {
        auto attr = element.attribute(key);
        if (!attr.has_value())
            continue;
        if (attr->length_in_code_units() > 1024)
            return true;
        auto raw = attr->utf16_view().to_utf8(AllowLonelySurrogates::No);
        if (raw.is_error())
            return true;
        auto text = raw.value().bytes_as_string_view();
        for (auto needle : { "password"sv, "passcode"sv, "one-time"sv, "one_time"sv, "credit-card"sv, "creditcard"sv, "cc-number"sv, "pin-entry"sv, "security-code"sv, "private-key"sv, "secret"sv, "textbox"sv, "payment"sv, "checkout"sv, "card-number"sv, "otp-code"sv, "recovery-code"sv })
            if (text.contains(needle, CaseSensitivity::CaseInsensitive))
                return true;
        if (text.equals_ignoring_ascii_case("otp"sv) || text.equals_ignoring_ascii_case("cvv"sv))
            return true;
    }
    return false;
}

String identity(Element& element)
{
    size_t index = 0;
    for (auto const& key : { Web::HTML::AttributeNames::id, "data-testid"_utf16_fly_string, "data-test"_utf16_fly_string, "itemprop"_utf16_fly_string, "aria-label"_utf16_fly_string }) {
        ++index;
        auto attr = element.attribute(key);
        if (!attr.has_value() || !attr->length_in_code_units() || attr->length_in_code_units() > 96)
            continue;
        auto text = attr->utf16_view().to_utf8(AllowLonelySurrogates::No);
        if (!text.is_error() && text.value().bytes().size() <= 112)
            return MUST(String::formatted("{}={}", index, text.value()));
    }
    return {};
}

}

// Geometry and short rendered text stay inside WebContent. No selectors,
// scripts or events are executed. Rust projects a box map, one selected
// value or one matching update before we send any result back to the Hub.
void watch_elements(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 4096)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->body() || !document->window() || document->design_mode_enabled_state())
        return;
    auto query = JsonValue::from_string(command);
    if (query.is_error() || !query.value().is_object())
        return;
    auto mode = query.value().as_object().get_string("mode"sv).value_or(String {});
    if (!mode.is_one_of("map"sv, "choose"sv, "check"sv))
        return;

    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    auto width = document->window()->inner_width();
    auto height = document->window()->inner_height();
    JsonArray items;
    {
        Web::Layout::ForcedReadScope read { *document };
        if (has_sensitive_fields(*document, read))
            return;
        bool overflow = false;
        size_t bytes = 0;
        // Never allow omitted siblings to silently turn duplicate matches
        // into a unique one. An incomplete traversal cannot yield a value.
        auto visit = [&](auto& self, Element& el, size_t depth, String const& path, String const& region, String const& label, i64 parent) -> String {
            if (depth > 80 || path.bytes().size() > 380 || items.size() >= 4096 || bytes > 1500 * KiB) {
                overflow = true;
                return {};
            }
            auto const* style = el.layout_node(read);
            if ((style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden || style->visibility() != Web::CSS::Visibility::Visible)) || excluded(el))
                return {};

            auto key = identity(el);
            auto id = el.unique_id().value();
            StringBuilder buffer;
            size_t ordinal = 0;
            size_t parts = 0;
            bool small = true;
            bool inline_children = true;
            String prior;
            for (auto* child = el.first_child(); child && !overflow; child = child->next_sibling()) {
                if (auto* nested = as_if<Element>(child)) {
                    auto slot = MUST(String::formatted("{}/{}", path, ++ordinal));
                    auto part = self(self, *nested, depth + 1, slot, key.is_empty() ? region : key, prior.is_empty() ? label : prior, id);
                    prior = part.bytes().size() <= 112 ? part : String {};
                    auto const& tag = nested->local_name();
                    inline_children &= tag.is_one_of("span"sv, "b"sv, "i"sv, "strong"sv, "small"sv, "em"sv, "sup"sv, "sub"sv, "abbr"sv, "data"sv, "time"sv, "code"sv, "mark"sv, "u"sv, "wbr"sv);
                    if (part.is_empty()) {
                        small = false;
                    } else if (small && buffer.length() <= 640) {
                        ++parts;
                        buffer.append(part);
                    }
                    continue;
                }
                auto* text = as_if<Web::DOM::Text>(child);
                if (!text || !small || !text->layout_node(read))
                    continue;
                auto part = text->data().utf16_view();
                if (part.length_in_code_units() > 320 || buffer.length() > 640) {
                    small = false;
                    continue;
                }
                auto data = part.to_utf8(AllowLonelySurrogates::No);
                if (data.is_error()) {
                    small = false;
                    continue;
                }
                if (!data.value().bytes_as_string_view().trim_whitespace().is_empty())
                    ++parts;
                buffer.append(data.value());
            }
            if (overflow || !small || !parts || buffer.length() > 640 || !inline_children)
                return {};
            auto text = buffer.to_string_without_validation();
            if ((!ordinal || parts > 1 || !key.is_empty()) && style && !el.local_name().is_one_of("body"sv, "main"sv, "article"sv)) {
                auto rect = el.bounding_client_rect_assuming_layout_clean();
                if (rect.is_empty() || (mode == "map"sv && (rect.x() >= width || rect.y() >= height || rect.right() <= 0 || rect.bottom() <= 0)))
                    return text;
                auto name = el.local_name().view().to_utf8(AllowLonelySurrogates::No);
                if (name.is_error() || name.value().bytes().size() > 32)
                    return text;
                JsonObject item;
                item.set("tag"sv, name.release_value());
                item.set("id"sv, id);
                item.set("parent"sv, parent);
                item.set("text"sv, text);
                item.set("region"sv, region);
                item.set("key"sv, move(key));
                item.set("path"sv, path);
                item.set("anchor"sv, label);
                JsonArray bounds;
                bounds.must_append(rect.x().to_int());
                bounds.must_append(rect.y().to_int());
                bounds.must_append(rect.width().to_int());
                bounds.must_append(rect.height().to_int());
                item.set("rect"sv, move(bounds));
                auto serialized = item.serialized();
                bytes += serialized.bytes().size();
                items.must_append(move(item));
            }
            return text;
        };
        visit(visit, *document->body(), 0, "0"_string, {}, {}, 0);
        if (overflow)
            return;
    }
    JsonObject report;
    report.set("request"sv, query.release_value());
    report.set("items"sv, move(items));
    report.set("doc"sv, document->unique_id().value());
    project_watch(report.serialized(), output);
}

}
