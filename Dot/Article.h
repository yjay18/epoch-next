/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Text.h>
#include <LibWeb/HTML/AttributeNames.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>

namespace Dot {

// A read-only adapter for the top-level document in the sandboxed renderer. No page script,
// form values, shadow trees or frames cross this boundary. Only an explicit research request
// also collects destinations of visible text links. Rust chooses the article.
inline void append_article(Web::Page& page, StringBuilder& output, bool with_references = false)
{
    if (!page.has_local_traversable())
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->body() || document->serialized_url().bytes().size() > 4096)
        return;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    Web::Layout::ForcedReadScope read { *document };

    JsonArray blocks;
    JsonArray links;
    StringBuilder* link_text = nullptr;
    StringBuilder line;
    size_t remaining = 256 * 1024;
    size_t visited = 0;
    int next_article = 1;
    auto flush = [&](int region, StringView kind) {
        if (line.is_empty())
            return;
        auto text = line.to_string_without_validation();
        line.clear();
        if (text.bytes_as_string_view().trim_whitespace().is_empty())
            return;
        JsonArray block;
        block.must_append(region);
        block.must_append(MUST(String::from_utf8(kind)));
        block.must_append(move(text));
        blocks.must_append(move(block));
    };

    auto walk = [&](auto& self, Web::DOM::Node& node, size_t depth, int region, StringView kind) -> void {
        if (depth > 96)
            return;
        auto* layout = node.layout_node(read);
        if (auto* style = as_if<Web::Layout::NodeWithStyle>(layout); style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden))
            return;
        if (auto* text = as_if<Web::DOM::Text>(node)) {
            if (!layout || !layout->parent() || !layout->has_style_or_parent_with_style() || layout->parent()->visibility() != Web::CSS::Visibility::Visible)
                return;
            auto data = text->data().utf16_view();
            auto length = min(remaining, data.length_in_code_units());
            auto part = data.substring_view(0, length).to_utf8(AllowLonelySurrogates::No);
            if (!part.is_error()) {
                remaining -= length;
                line.append(part.value());
                if (link_text && link_text->length() + part.value().bytes().size() <= 600)
                    link_text->append(part.value());
            }
            return;
        }
        auto* element = as_if<Web::DOM::Element>(node);
        if (!element)
            return;
        auto const& tag = element->local_name();
        if (tag.is_one_of("nav"sv, "aside"sv, "footer"sv, "form"sv, "textarea"sv, "input"sv, "select"sv, "button"sv, "script"sv, "style"sv, "template"sv, "noscript"sv, "svg"sv, "iframe"sv, "dialog"sv)
            || element->has_attribute(Web::HTML::AttributeNames::contenteditable)
            || element->has_attribute(Web::HTML::AttributeNames::hidden)
            || element->get_attribute("aria-hidden"_utf16_fly_string) == "true"sv)
            return;
        auto heading = tag.is_one_of("h1"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv);
        auto block = heading || tag.is_one_of("p"sv, "div"sv, "section"sv, "article"sv, "main"sv, "li"sv, "br"sv, "blockquote"sv, "pre"sv, "tr"sv, "figcaption"sv, "header"sv);
        if (block)
            flush(region, kind);
        if (tag == "article"sv)
            region = ++next_article;
        else if (!region && (tag == "main"sv || element->get_attribute("role"_utf16_fly_string) == "main"sv))
            region = 1;
        if (heading)
            kind = tag == "h1"sv ? "title"sv : "heading"sv;
        else if (tag.is_one_of("li"sv, "blockquote"sv, "pre"sv))
            kind = tag == "li"sv ? "list"sv : tag == "pre"sv ? "code"sv : "quote"sv;
        if (tag.is_one_of("td"sv, "th"sv))
            line.append(' ');
        StringBuilder label;
        auto collect_link = with_references && !link_text && links.size() < 64 && tag == "a"sv && !element->has_attribute(Web::HTML::AttributeNames::download);
        if (collect_link)
            link_text = &label;
        for (auto* child = node.first_child(); child; child = child->next_sibling()) {
            if (!remaining || ++visited > 60000 || blocks.size() >= 4096)
                break;
            self(self, *child, depth + 1, region, kind);
        }
        if (collect_link) {
            link_text = nullptr;
            auto href = element->attribute(Web::HTML::AttributeNames::href);
            if (!label.is_empty() && href.has_value() && href->length_in_code_units() <= 2048) {
                if (auto url = document->encoding_parse_url(href->utf16_view()); url.has_value() && url->scheme() == "https"sv && !url->includes_credentials() && url->serialize().bytes().size() <= 2048) {
                    JsonArray link;
                    link.must_append(url->serialize());
                    link.must_append(label.to_string_without_validation());
                    links.must_append(move(link));
                }
            }
        }
        if (block)
            flush(region, kind);
    };
    walk(walk, *document->body(), 0, 0, "text"sv);
    flush(0, "text"sv);
    JsonObject result;
    // Field contents and attributes never leave the renderer. Report a single flag,
    // including for fields inside forms skipped by the article text walk.
    size_t checked = 0;
    auto sensitive = document->body()->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
        if (++checked > 60000)
            return Web::TraversalDecision::Break;
        auto* input = as_if<Web::HTML::HTMLInputElement>(node);
        if (!input || !input->layout_node(read))
            return Web::TraversalDecision::Continue;
        if (input->type_state() == Web::HTML::HTMLInputElement::TypeAttributeState::Password)
            return Web::TraversalDecision::Break;
        if (auto hint = input->attribute(Web::HTML::AttributeNames::autocomplete); hint.has_value()) {
            if (hint->length_in_code_units() > 256)
                return Web::TraversalDecision::Break;
            auto text = hint->utf16_view().to_utf8(AllowLonelySurrogates::No);
            if (text.is_error() || text.value().bytes_as_string_view().contains("cc-"sv, CaseSensitivity::CaseInsensitive) || text.value().equals_ignoring_ascii_case("one-time-code"sv))
                return Web::TraversalDecision::Break;
        }
        return Web::TraversalDecision::Continue;
    }) == Web::TraversalDecision::Break;
    result.set("sensitive"sv, sensitive);
    result.set("url"sv, document->serialized_url());
    result.set("partial"sv, !remaining || visited > 60000 || blocks.size() >= 4096);
    result.set("blocks"sv, move(blocks));
    if (with_references && !sensitive)
        result.set("links"sv, move(links));
    output.append(result.serialized());
}

}
