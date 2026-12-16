/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/AttributeNames.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/Layout/Node.h>

namespace Epoch {

inline bool is_sensitive_autocomplete(StringView value)
{
    return value.contains("cc-"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("one-time-code"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("current-password"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("new-password"sv, CaseSensitivity::CaseInsensitive);
}

inline bool is_sensitive_input(Web::HTML::HTMLInputElement const& input)
{
    if (input.type_state() == Web::HTML::HTMLInputElement::TypeAttributeState::Password)
        return true;
    if (auto hint = input.attribute(Web::HTML::AttributeNames::autocomplete); hint.has_value()) {
        if (hint->length_in_code_units() > 256)
            return true;
        auto text = hint->utf16_view().to_utf8(AllowLonelySurrogates::No);
        if (text.is_error() || is_sensitive_autocomplete(text.value()))
            return true;
    }
    return false;
}

// The caller has already checked that the top-level document has a body.
inline bool has_sensitive_fields(Web::DOM::Document& document, Web::Layout::BegunRead const& read)
{
    // Field contents and attributes never leave the renderer. Report a single flag,
    // including for fields inside forms skipped by the article text walk.
    size_t checked = 0;
    return document.body()->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
        if (++checked > 60000)
            return Web::TraversalDecision::Break;
        auto* input = as_if<Web::HTML::HTMLInputElement>(node);
        if (!input || !input->layout_node(read))
            return Web::TraversalDecision::Continue;
        if (is_sensitive_input(*input))
            return Web::TraversalDecision::Break;
        return Web::TraversalDecision::Continue;
    }) == Web::TraversalDecision::Break;
}

}
