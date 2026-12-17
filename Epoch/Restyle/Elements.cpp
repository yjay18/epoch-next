/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <Epoch/DocumentCheck.h>
#include <Epoch/Restyle/Elements.h>
#include <LibGfx/Color.h>
#include <LibWeb/CSS/ComputedValues.h>
#include <LibWeb/CSS/StyleScope.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>
#include <math.h>

namespace Epoch {
namespace {

struct ActiveRestyle {
    u64 handle { 0 };
    String css;
};

static thread_local NeverDestroyed<HashMap<Web::DOM::Document const*, ActiveRestyle>> s_restyle_sheets;

constexpr size_t MAX_OUTLINE_VISITED = 60000;
constexpr size_t MAX_OUTLINE_NODES = 80;
constexpr size_t MAX_OUTLINE_COLORS = 8;
constexpr size_t MAX_OUTLINE_SIZES = 8;
constexpr size_t MAX_OUTLINE_CLASSES = 6;
constexpr size_t MAX_RESTYLE_CSS_BYTES = 16 * 1024;

bool is_skipped_tag(StringView tag)
{
    return tag.is_one_of("script"sv, "style"sv, "noscript"sv, "template"sv, "iframe"sv, "object"sv, "embed"sv, "link"sv, "meta"sv, "base"sv, "title"sv);
}

bool is_structural_tag(StringView tag)
{
    return tag.is_one_of("body"sv, "header"sv, "nav"sv, "main"sv, "aside"sv, "footer"sv, "section"sv, "article"sv, "h1"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv, "form"sv, "table"sv, "ul"sv, "ol"sv, "button"sv, "a"sv, "input"sv, "p"sv);
}

void append_unique_string(Vector<String>& list, String value, size_t cap)
{
    if (value.is_empty() || list.size() >= cap || list.contains_slow(value))
        return;
    list.append(move(value));
}

void collect_outline(Web::DOM::Document& document, StringBuilder& output)
{
    document.update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    Web::Layout::ForcedReadScope read { document };

    if (has_sensitive_controls(document)) {
        output.append(R"({"sensitive":true})"sv);
        return;
    }

    Vector<String> bg_colors;
    Vector<String> text_colors;
    Vector<double> font_sizes;
    JsonArray nodes;
    size_t visited = 0;

    auto append_font_size = [&](double size) {
        if (!isfinite(size) || size < 1.0 || size > 256.0 || font_sizes.size() >= MAX_OUTLINE_SIZES)
            return;
        for (double existing : font_sizes) {
            if (fabs(existing - size) < 0.05)
                return;
        }
        font_sizes.append(size);
    };

    auto walk = [&](auto& self, Web::DOM::Node& node, size_t depth) -> void {
        if (depth > 96 || visited >= MAX_OUTLINE_VISITED || nodes.size() >= MAX_OUTLINE_NODES)
            return;
        auto* el = as_if<Web::DOM::Element>(node);
        if (!el)
            return;
        ++visited;

        auto tag_utf8 = el->local_name().view().to_utf8(AllowLonelySurrogates::No);
        if (tag_utf8.is_error())
            return;
        auto tag = tag_utf8.release_value();
        if (is_skipped_tag(tag))
            return;

        String id;
        if (auto const& raw_id = el->id(); raw_id.has_value() && raw_id->view().length_in_code_units() <= 64) {
            if (auto utf8 = raw_id->view().to_utf8(AllowLonelySurrogates::No); !utf8.is_error())
                id = utf8.release_value();
        }

        JsonArray classes;
        for (auto const& cls : el->class_names()) {
            if (classes.size() >= MAX_OUTLINE_CLASSES)
                break;
            if (cls.view().length_in_code_units() > 48)
                continue;
            if (auto utf8 = cls.view().to_utf8(AllowLonelySurrogates::No); !utf8.is_error() && !utf8.value().is_empty())
                classes.must_append(utf8.release_value());
        }

        auto role = attr_utf8(*el, "role"_utf16_fly_string);
        auto const* layout = el->layout_node(read);
        if (nodes.size() < MAX_OUTLINE_NODES && (is_structural_tag(tag) || !id.is_empty() || !classes.is_empty() || !role.is_empty())) {
            JsonObject row;
            row.set("tag"sv, tag);
            if (!id.is_empty())
                row.set("id"sv, move(id));
            if (!classes.is_empty())
                row.set("classes"sv, move(classes));
            if (!role.is_empty())
                row.set("role"sv, move(role));
            if (layout && layout->has_style()) {
                auto bg = layout->background_color();
                if (bg.alpha() > 0) {
                    auto bg_str = bg.to_string(Gfx::Color::HTMLCompatibleSerialization::Yes);
                    append_unique_string(bg_colors, bg_str, MAX_OUTLINE_COLORS);
                    row.set("bg"sv, move(bg_str));
                }
                auto fg = layout->color();
                if (fg.alpha() > 0) {
                    auto fg_str = fg.to_string(Gfx::Color::HTMLCompatibleSerialization::Yes);
                    append_unique_string(text_colors, fg_str, MAX_OUTLINE_COLORS);
                    row.set("color"sv, move(fg_str));
                }
                auto size = layout->style_group<Web::CSS::ComputedValues::FontValues>().font_size.to_double();
                if (isfinite(size) && size >= 1.0 && size <= 256.0) {
                    append_font_size(size);
                    row.set("fontSize"sv, size);
                }
            }
            nodes.must_append(move(row));
        }

        for (auto* child = el->first_child(); child; child = child->next_sibling()) {
            if (visited >= MAX_OUTLINE_VISITED || nodes.size() >= MAX_OUTLINE_NODES)
                break;
            self(self, *child, depth + 1);
        }
    };

    walk(walk, *document.body(), 0);

    JsonArray bg_json;
    for (auto const& c : bg_colors)
        bg_json.must_append(c);
    JsonArray text_json;
    for (auto const& c : text_colors)
        text_json.must_append(c);
    JsonArray sizes_json;
    for (double s : font_sizes)
        sizes_json.must_append(s);

    JsonObject colors;
    colors.set("bg"sv, move(bg_json));
    colors.set("text"sv, move(text_json));

    JsonObject result;
    result.set("sensitive"sv, false);
    result.set("url"sv, document.serialized_url());
    auto doc_title = document.title();
    auto title_utf8 = doc_title.utf16_view().to_utf8(AllowLonelySurrogates::No);
    result.set("title"sv, title_utf8.is_error() ? String {} : title_utf8.release_value());
    result.set("colors"sv, move(colors));
    result.set("fontSizes"sv, move(sizes_json));
    result.set("nodes"sv, move(nodes));
    output.append(result.serialized());
}

}

bool has_active_restyle(Web::DOM::Document const& document)
{
    return !s_restyle_sheets->is_empty() && s_restyle_sheets->contains(&document);
}

void note_restyle_sheet(Web::DOM::Document& document, u64 handle, String css)
{
    if (auto existing = s_restyle_sheets->take(&document); existing.has_value() && existing->handle != handle)
        document.style_scope().remove_injected_style_sheet(existing->handle);
    s_restyle_sheets->set(&document, ActiveRestyle { .handle = handle, .css = move(css) });
}

void forget_restyle_sheet(Web::DOM::Document const& document)
{
    s_restyle_sheets->remove(&document);
}

void clear_restyle_sheet(Web::DOM::Document& document)
{
    if (auto existing = s_restyle_sheets->take(&document); existing.has_value())
        document.style_scope().remove_injected_style_sheet(existing->handle);
}

void recheck_restyle_on_element(Web::DOM::Element& element)
{
    if (s_restyle_sheets->is_empty() || !is_sensitive_element(element))
        return;
    auto& doc = element.document();
    if (has_active_restyle(doc)) {
        clear_restyle_sheet(doc);
        return;
    }
    // A field inside a frame in this process clears the restyle of the page around it.
    auto navigable = doc.navigable();
    if (!navigable)
        return;
    auto* top = as_if<Web::HTML::LocalNavigable>(*navigable->top_level_traversable());
    if (!top)
        return;
    if (auto top_doc = top->active_document(); top_doc && has_active_restyle(*top_doc))
        clear_restyle_sheet(*top_doc);
}

void restyle_document(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable())
        return;
    auto document = page.local_traversable()->active_document();
    if (!document)
        return;

    if (command == "clear"sv) {
        clear_restyle_sheet(*document);
        output.append(R"({"applied":false,"cleared":true})"sv);
        return;
    }

    if (command == "check"sv) {
        if (has_active_restyle(*document) && has_sensitive_controls(*document)) {
            clear_restyle_sheet(*document);
            output.append(R"({"sensitive":true,"applied":false})"sv);
            return;
        }
        output.append(has_active_restyle(*document) ? R"({"sensitive":false,"applied":true})"sv : R"({"sensitive":false,"applied":false})"sv);
        return;
    }

    if (command == "outline"sv) {
        if (!document->body() || document->design_mode_enabled_state() || document->serialized_url().bytes().size() > 4096)
            return;
        collect_outline(*document, output);
        return;
    }

    if (command.starts_with("apply:"sv)) {
        auto parsed = JsonValue::from_string(command.substring_view(6));
        if (parsed.is_error() || !parsed.value().is_object() || !document->is_fully_active() || document->design_mode_enabled_state()) {
            output.append(R"({"applied":false})"sv);
            return;
        }
        auto const& query = parsed.value().as_object();
        auto id = document->id();
        if ((query.has("namespace"sv) && query.get_u64("namespace"sv) != id.namespace_id)
            || (query.has("doc"sv) && query.get_u64("doc"sv) != id.local_id)
            || (query.has("url"sv) && query.get_string("url"sv) != document->serialized_url())) {
            output.append(R"({"applied":false})"sv);
            return;
        }
        auto css = query.get_string("css"sv);
        if (!css.has_value() || css->is_empty() || css->bytes().size() > MAX_RESTYLE_CSS_BYTES) {
            clear_restyle_sheet(*document);
            output.append(R"({"applied":false})"sv);
            return;
        }
        if (has_sensitive_controls(*document)) {
            clear_restyle_sheet(*document);
            output.append(R"({"applied":false,"sensitive":true})"sv);
            return;
        }
        if (auto existing = s_restyle_sheets->find(document.ptr()); existing != s_restyle_sheets->end() && existing->value.css == *css) {
            output.append(R"({"applied":true})"sv);
            return;
        }
        auto handle = document->style_scope().add_injected_style_sheet(Utf16String::from_utf8(*css), Web::CSS::CascadeOrigin::Author);
        note_restyle_sheet(*document, handle, css.release_value());
        output.append(R"({"applied":true})"sv);
        return;
    }
}

}
