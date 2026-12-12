/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <Dot/DocumentCheck.h>
#include <Dot/Highlights/Paint.h>
#include <LibWeb/DOM/Range.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/Layout/LayoutRustFFI.h>
#include <LibWeb/Layout/TextNode.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Painting/BoxViews.h>
#include <LibWeb/Painting/HitTestResult.h>
#include <LibWeb/Selection/Selection.h>

namespace Dot {
namespace {

using Document = Web::DOM::Document;
using Text = Web::DOM::Text;
using Element = Web::HTML::HTMLElement;

struct Span {
    String id;
    i64 node;
    u32 start;
    u32 end;
    unsigned hash;

    Text* current(Document& document) const
    {
        auto* text = as_if<Text>(Web::DOM::Node::from_unique_id(Web::UniqueNodeID { node }));
        if (text && &text->document() == &document && text->is_connected() && end <= text->length() && text->data().hash() == hash)
            return text;
        return nullptr;
    }
};

// Neither GC roots nor JS objects. Finalization drops the numeric handles.
// No work proportional to the document size during painting.
static thread_local NeverDestroyed<HashMap<Document const*, Vector<Span>>> s_spans;

void invalidate(Document& document, Vector<Span> const& spans)
{
    for (auto const& span : spans) {
        if (auto* text = span.current(document))
            text->set_needs_repaint(Web::InvalidateDisplayList::PaintCommands);
    }
}

void replace(Document& document, Vector<Span> spans)
{
    if (auto old = s_spans->take(&document); old.has_value())
        invalidate(document, *old);
    if (!spans.is_empty()) {
        invalidate(document, spans);
        s_spans->set(&document, move(spans));
    }
}

bool collect_text(Web::Layout::BegunRead const& read, Element& body, JsonArray& nodes)
{
    size_t bytes = 0;
    bool separate = false;
    auto visit = [&](auto& self, Element& element, size_t depth) -> bool {
        if (depth > 96)
            return false;
        auto const& tag = element.local_name();
        auto const* layout = element.layout_node(read);
        using namespace Web::HTML;
        if (tag.is_one_of("script"sv, "noscript"sv, "style"sv, "template"sv, "form"sv, "button"sv, "input"sv, "select"sv, "textarea"sv, "option"sv, "iframe"sv, "object"sv, "canvas"sv, "video"sv, "audio"sv)
            || element.has_attribute(AttributeNames::contenteditable)
            || element.has_attribute(AttributeNames::hidden)
            || element.has_attribute(AttributeNames::inert)
            || element.get_attribute("aria-hidden"_utf16_fly_string) == "true"sv
            || (layout && (layout->opacity() == 0 || layout->content_visibility() == Web::CSS::ContentVisibility::Hidden || layout->visibility() != Web::CSS::Visibility::Visible)))
            return true;
        bool block = tag == "br"sv || (layout && layout->display().is_block_outside());
        separate |= block;
        for (auto* child = element.first_child(); child; child = child->next_sibling()) {
            if (auto* nested = as_if<Element>(child)) {
                if (!self(self, *nested, depth + 1))
                    return false;
                continue;
            }
            auto* text = as_if<Text>(child);
            if (!text || !text->length() || !text->layout_node(read))
                continue;
            if (nodes.size() >= 16384 || text->length() > 512 * KiB)
                return false;
            auto data = text->data().utf16_view().to_utf8(AllowLonelySurrogates::No);
            if (data.is_error())
                return false;
            bytes += data.value().bytes().size();
            if (bytes > 512 * KiB)
                return false;
            JsonObject item;
            item.set("id"sv, text->unique_id().value());
            item.set("space"sv, exchange(separate, false));
            item.set("text"sv, data.release_value());
            nodes.must_append(move(item));
        }
        separate |= block;
        return true;
    };
    return visit(visit, body, 0);
}

void hit_test(Document& document, Web::Layout::BegunRead const& read, JsonObject const& query, StringBuilder& output)
{
    auto it = s_spans->find(&document);
    auto x = query.get_integer<i32>("x"sv);
    auto y = query.get_integer<i32>("y"sv);
    if (it == s_spans->end() || !x.has_value() || !y.has_value() || *x < 0 || *y < 0 || *x > 65535 || *y > 65535)
        return;
    auto caret = document.caret_position_from_point(read, Web::CSSPixelPoint { *x, *y });
    if (!caret.has_value())
        return;
    auto edge = caret->boundary_point();
    if (!edge.has_value())
        return;
    for (auto const& span : it->value) {
        if (span.current(document) == edge->node.ptr() && edge->offset >= span.start && edge->offset < span.end) {
            output.append(span.id);
            return;
        }
    }
}

void install(Document& document, JsonArray const& matches, StringBuilder& output)
{
    Vector<Span> spans;
    for (auto const& entry : matches.values()) {
        if (!entry.is_object())
            return;
        auto const& item = entry.as_object();
        auto id = item.get_string("id"sv);
        auto pieces = item.get_array("spans"sv);
        if (!id.has_value() || !pieces.has_value() || id->bytes().size() != 32 || spans.size() + pieces->size() > 256)
            return;
        for (auto const& piece : pieces->values()) {
            if (!piece.is_array() || piece.as_array().size() != 3)
                return;
            auto const& tuple = piece.as_array();
            if (!tuple[0].is_integer<i64>() || !tuple[1].is_integer<u32>() || !tuple[2].is_integer<u32>())
                return;
            auto node = tuple[0].as_integer<i64>();
            auto start = tuple[1].as_integer<u32>();
            auto end = tuple[2].as_integer<u32>();
            auto* text = as_if<Text>(Web::DOM::Node::from_unique_id(Web::UniqueNodeID { node }));
            if (!text || &text->document() != &document || start >= end || end > text->length())
                return;
            spans.append({ *id, node, start, end, text->data().hash() });
        }
    }
    replace(document, move(spans));
    output.appendff("{}", matches.size());
}

}

void forget_page_highlights(Document& document)
{
    s_spans->remove(&document);
}

void append_page_highlights(Web::Layout::BegunRead const& read, Document& document, Vector<Web::Layout::RustFFI::FfiTextFragmentIndicationRange>& ranges)
{
    if (s_spans->is_empty())
        return;
    auto it = s_spans->find(&document);
    if (it == s_spans->end())
        return;
    for (auto const& span : it->value) {
        auto* text = span.current(document);
        if (!text)
            continue;
        if (auto* layout = as_if<Web::Layout::TextNode>(text->unsafe_layout_node(read)))
            ranges.append({ .text_node = Web::Painting::committed_row_slot(*layout), .start = span.start, .end = span.end });
    }
}

void page_highlights(Web::Page& page, StringView command, StringBuilder& output, void (*locate)(StringView, StringBuilder&))
{
    if (!page.has_local_traversable())
        return;
    auto document = page.local_traversable()->active_document();
    if (!document)
        return;
    if (command == "clear"sv) {
        replace(*document, {});
        output.append('0');
        return;
    }
    auto parsed = JsonValue::from_string(command);
    if (parsed.is_error() || !parsed.value().is_object() || !document->body() || document->design_mode_enabled_state())
        return;
    auto const& query = parsed.value().as_object();
    auto id = document->id();
    if (!document->is_fully_active() || query.get_u64("namespace"sv) != id.namespace_id || query.get_u64("doc"sv) != id.local_id
        || query.get_string("url"sv) != document->serialized_url())
        return;
    bool grab = query.get_bool("grab"sv).value_or(false);
    JsonObject input;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    {
        Web::Layout::ForcedReadScope read { *document };
        if (query.has("x"sv))
            return hit_test(*document, read, query, output);
        if (has_sensitive_fields(*document, read))
            return;
        if (grab) {
            auto selection = document->get_selection();
            auto range = selection ? selection->range() : nullptr;
            if (!range || range->collapsed())
                return;
            JsonArray endpoints;
            endpoints.must_append(range->start_container()->unique_id().value());
            endpoints.must_append(range->start_offset());
            endpoints.must_append(range->end_container()->unique_id().value());
            endpoints.must_append(range->end_offset());
            input.set("selection"sv, move(endpoints));
        } else {
            auto marks = query.get_array("marks"sv);
            if (!marks.has_value() || marks->size() > 32)
                return;
            input.set("marks"sv, *marks);
        }
        JsonArray nodes;
        if (!collect_text(read, *document->body(), nodes))
            return;
        input.set("nodes"sv, move(nodes));
    }
    StringBuilder result;
    auto serialized = input.serialized();
    locate(serialized.bytes_as_string_view(), result);
    auto response = JsonValue::from_string(result.string_view());
    if (response.is_error() || !response.value().is_object())
        return;
    auto const& projection = response.value().as_object();
    if (grab) {
        if (auto anchor = projection.get_object("anchor"sv); anchor.has_value())
            output.append(anchor->serialized());
    } else if (auto matches = projection.get_array("matched"sv); matches.has_value()) {
        install(*document, *matches, output);
    }
}

}
