/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/DocumentCheck.h>
#include <Epoch/Inspector/Type.h>
#include <LibGfx/Font/Font.h>
#include <LibGfx/FontCascadeList.h>
#include <LibWeb/CSS/Enums.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Range.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/HTML/HTMLTextAreaElement.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/NavigableContainer.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/Page/EventHandler.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Painting/HitTestResult.h>

namespace Epoch {

// A hit identifies a text fragment, including gaps between glyphs.
// Require one of the two adjacent glyphs to contain the actual point.
static Optional<u32> glyph_at(Web::DOM::Text& node, size_t offset, int x, int y)
{
    auto text = node.data().utf16_view();
    if (offset > text.length_in_code_units())
        return {};
    for (bool preceding : { false, true }) {
        auto slot = offset;
        if (preceding && slot > 0)
            --slot;
        if (slot >= text.length_in_code_units())
            continue;
        if (slot > 0 && AK::UnicodeUtils::is_utf16_low_surrogate(text.code_unit_at(slot)))
            --slot;
        auto point = text.code_point_at(slot);
        if (point <= 32 || point == 0xfffd)
            continue;
        auto end = slot + (point > 0xffff ? 2 : 1);
        auto glyph = Web::DOM::Range::create(node, slot, node, end);
        if (glyph->bounding_client_rect().contains(x, y))
            return point;
    }
    return {};
}

static void dictate_focused(Web::Page& page, JsonObject const& req, StringBuilder& output)
{
    auto reply = [&](bool ok, StringView reason = {}) {
        JsonObject out;
        out.set("ok"sv, ok);
        if (!reason.is_empty())
            out.set("reason"sv, MUST(String::from_utf8(reason)));
        output.append(out.serialized());
    };
    if (!page.has_local_traversable())
        return reply(false, "no-field"sv);
    auto top_doc = page.local_traversable()->active_document();
    if (!top_doc || !top_doc->is_fully_active() || !top_doc->body() || !top_doc->window())
        return reply(false, "no-field"sv);
    auto top_id = top_doc->id();
    if (req.get_u64("namespace"sv) != top_id.namespace_id
        || req.get_u64("doc"sv) != top_id.local_id
        || req.get_string("url"sv) != top_doc->serialized_url())
        return reply(false, "stale"sv);

    auto navigable = page.hosted_focused_navigable();
    auto focused_doc = navigable ? navigable->active_document() : nullptr;
    if (!focused_doc || !focused_doc->is_fully_active() || !focused_doc->window())
        return reply(false, "no-field"sv);

    Web::HTML::Navigable* nav = navigable.ptr();
    size_t depth = 0;
    while (nav && nav != page.local_traversable().ptr()) {
        if (++depth > 32)
            return reply(false, "sensitive"sv);
        if (auto container = nav->container(); container && is_sensitive_element(*container))
            return reply(false, "sensitive"sv);
        nav = nav->parent().ptr();
    }
    if (!nav)
        return reply(false, "no-field"sv);

    auto* focused = focused_doc->focused_area().ptr();
    if (!focused || !focused_doc->active_input_events_target())
        return reply(false, "no-field"sv);

    auto check_node_sensitive = [](Web::DOM::Node* node) -> bool {
        size_t steps = 0;
        for (auto* cur = node; cur && steps < 32; cur = cur->parent_or_shadow_host(), ++steps) {
            auto* el = as_if<Web::DOM::Element>(*cur);
            if (!el)
                continue;
            if (is_sensitive_element(*el))
                return true;
            if (el->is_editable_or_editing_host() && is_sensitive_control(*el))
                return true;
            if (!cur->is_editable())
                break;
        }
        return false;
    };
    if (check_node_sensitive(focused)
        || (focused_doc->active_element() && check_node_sensitive(const_cast<Web::DOM::Element*>(focused_doc->active_element()))))
        return reply(false, "sensitive"sv);

    if (auto* input = as_if<Web::HTML::HTMLInputElement>(*focused)) {
        if (!input->is_mutable() || input->is_disabled_form_control() || !input->can_have_text_editing_cursor())
            return reply(false, "no-field"sv);
    } else if (auto* textarea = as_if<Web::HTML::HTMLTextAreaElement>(*focused)) {
        if (!textarea->is_mutable() || textarea->is_disabled_form_control())
            return reply(false, "no-field"sv);
    } else if (!focused->is_editable_or_editing_host()) {
        return reply(false, "no-field"sv);
    }

    auto kind = req.get_string("kind"sv).value_or(String {});
    if (kind == "dictate-check"sv)
        return reply(true);

    auto text = req.get_string("text"sv);
    if (!text.has_value() || text->is_empty() || text->bytes().size() > 4096)
        return reply(false, "invalid"sv);

    Web::HTML::TemporaryExecutionContext execution { focused_doc->relevant_settings_object() };
    auto result = navigable->event_handler().insert_replacement_text(Utf16String::from_utf8(*text));
    if (result != Web::EventResult::Handled)
        return reply(false, "no-field"sv);
    return reply(true);
}

void identify_type(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 16 * KiB)
        return;
    auto parsed = JsonValue::from_string(command);
    if (parsed.is_error() || !parsed.value().is_object())
        return;
    auto const& obj = parsed.value().as_object();
    auto method = obj.get_string("kind"sv).value_or(String {});
    if (method.is_one_of("dictate"sv, "dictate-check"sv))
        return dictate_focused(page, obj, output);
    if (command.length() > 128)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->body() || document->design_mode_enabled_state())
        return;
    auto x = obj.get_integer<i32>("x"sv);
    auto y = obj.get_integer<i32>("y"sv);
    if (!x.has_value() || !y.has_value() || *x < 0 || *y < 0 || *x > 65535 || *y > 65535)
        return;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    Web::Layout::ForcedReadScope read { *document };
    if (has_sensitive_fields(*document, read))
        return;
    JsonObject source;
    source.set("url"sv, document->serialized_url());
    source.set("doc"sv, document->unique_id().value());
    source.set("sensitive"sv, false);
    if (method == "area"sv || method == "image"sv) {
        JsonObject answer;
        if (method == "image"sv) {
            auto hit = document->hit_test(read, Web::CSSPixelPoint { *x, *y });
            auto* element = hit.has_value() ? as_if<Web::DOM::Element>(hit->dom_node()) : nullptr;
            if (!element || &element->root() != document.ptr() || element->local_name() != "img"sv || element->is_editable_or_editing_host())
                return;
            auto rect = element->bounding_client_rect_assuming_layout_clean();
            if (rect.is_empty())
                return;
            JsonObject bounds;
            bounds.set("x"sv, rect.x().to_int());
            bounds.set("y"sv, rect.y().to_int());
            bounds.set("w"sv, rect.width().to_int());
            bounds.set("h"sv, rect.height().to_int());
            answer.set("bounds"sv, move(bounds));
        }
        answer.set("document"sv, move(source));
        output.append(answer.serialized());
        return;
    }
    if (method != "font"sv)
        return;
    auto hit = document->hit_test(read, Web::CSSPixelPoint { *x, *y });
    if (!hit.has_value() || !hit->is_text_fragment)
        return;
    auto* text = as_if<Web::DOM::Text>(hit->dom_node());
    if (!text || text->is_editable_or_editing_host() || &text->root() != document.ptr())
        return;
    auto point = glyph_at(*text, hit->index_in_node, *x, *y);
    auto* layout = text->layout_node(read);
    if (!point.has_value() || !layout || !layout->parent() || !layout->parent()->has_style())
        return;
    auto const& style = *layout->parent();
    if (style.visibility() != Web::CSS::Visibility::Visible || style.opacity() == 0)
        return;
    // The frozen cascade has the same local fallback choices as the paint
    // path. Looking up the selected code point cannot request a font load.
    auto const& face = style.font_list().font_for_code_point(*point, {}, Gfx::FontCascadeList::Lookup::Frozen);
    auto const& values = style.style_group<Web::CSS::ComputedValues::FontValues>();
    auto keyword = values.font_style_keyword();
    auto family = face.family().view().to_utf8(AllowLonelySurrogates::No);
    if (family.is_error() || family.value().bytes().size() > 384)
        return;
    JsonObject result;
    result.set("family"sv, family.release_value());
    result.set("weight"sv, values.font_weight);
    result.set("size"sv, values.font_size.to_double());
    result.set("line"sv, values.line_height_used_value().to_double());
    result.set("tracking"sv, style.style_group<Web::CSS::ComputedValues::InheritedTextValues>().letter_spacing_value().to_double());
    result.set("style"sv, keyword == Web::CSS::FontStyleKeyword::Italic ? "italic"sv : keyword == Web::CSS::FontStyleKeyword::Oblique ? "oblique"sv
                                                                                                                                      : "normal"sv);
    auto color = style.color();
    JsonArray rgb;
    rgb.must_append(color.red());
    rgb.must_append(color.green());
    rgb.must_append(color.blue());
    result.set("rgb"sv, move(rgb));
    result.set("document"sv, move(source));
    output.append(result.serialized());
}

}
