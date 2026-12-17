/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/NodeList.h>
#include <LibWeb/DOM/ShadowRoot.h>
#include <LibWeb/HTML/AttributeNames.h>
#include <LibWeb/HTML/HTMLElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/NavigableContainer.h>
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

inline bool contains_payment_token(StringView value)
{
    return value.contains("cc-"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("card-number"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("cardnumber"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("card-num"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("credit-card"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("cvv"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("cvc"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("csc"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("one-time-code"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("passcode"sv, CaseSensitivity::CaseInsensitive)
        || value.contains("password"sv, CaseSensitivity::CaseInsensitive);
}

inline String attr_utf8(Web::DOM::Element const& el, Utf16FlyString const& name)
{
    auto attr = el.attribute(name);
    if (!attr.has_value() || attr->length_in_code_units() > 256)
        return {};
    auto utf8 = attr->utf16_view().to_utf8(AllowLonelySurrogates::No);
    if (utf8.is_error())
        return {};
    return utf8.release_value();
}

inline bool is_sensitive_label(Web::HTML::HTMLElement& el)
{
    auto labels = el.labels();
    if (!labels)
        return false;
    for (u32 i = 0; i < labels->length() && i < 4; ++i) {
        auto text = labels->item(i)->descendant_text_content();
        auto utf8 = text.utf16_view().substring_view(0, min(text.length_in_code_units(), static_cast<size_t>(200))).to_utf8(AllowLonelySurrogates::No);
        if (utf8.is_error())
            return true;
        for (auto phrase : { "password"sv, "passcode"sv, "one-time"sv, "verification code"sv, "security code"sv, "card number"sv, "cvv"sv, "cvc"sv, "expiry"sv, "expiration"sv }) {
            if (utf8.value().contains(phrase, CaseSensitivity::CaseInsensitive))
                return true;
        }
    }
    return false;
}

inline bool is_sensitive_control(Web::DOM::Element& el)
{
    if (auto* input = as_if<Web::HTML::HTMLInputElement>(el)) {
        if (is_sensitive_input(*input))
            return true;
    }
    if (auto* html = as_if<Web::HTML::HTMLElement>(el); html && is_sensitive_label(*html))
        return true;
    for (auto const& attr_name : {
             Web::HTML::AttributeNames::autocomplete,
             Web::HTML::AttributeNames::name,
             Web::HTML::AttributeNames::id,
             Web::HTML::AttributeNames::placeholder,
             "aria-label"_utf16_fly_string,
         }) {
        auto val = attr_utf8(el, attr_name);
        if (!val.is_empty() && contains_payment_token(val))
            return true;
    }
    return false;
}

inline String attr_prefix_utf8(Web::DOM::Element const& el, Utf16FlyString const& name)
{
    auto attr = el.attribute(name);
    if (!attr.has_value())
        return {};
    auto view = attr->utf16_view();
    auto utf8 = view.substring_view(0, min(view.length_in_code_units(), static_cast<size_t>(300))).to_utf8(AllowLonelySurrogates::Yes);
    if (utf8.is_error())
        return {};
    return utf8.release_value();
}

// A frame from another process cannot be searched, so go by how the page labels it.
inline bool is_sensitive_frame(Web::DOM::Element& el)
{
    if (attr_prefix_utf8(el, Web::HTML::AttributeNames::allow).contains("payment"sv, CaseSensitivity::CaseInsensitive))
        return true;
    for (auto const& attr_name : {
             Web::HTML::AttributeNames::title,
             Web::HTML::AttributeNames::name,
             Web::HTML::AttributeNames::id,
             Web::HTML::AttributeNames::src,
         }) {
        auto val = attr_prefix_utf8(el, attr_name);
        if (contains_payment_token(val))
            return true;
        for (auto token : { "payment"sv, "card"sv, "checkout"sv, "paypal"sv, "stripe"sv, "braintree"sv, "adyen"sv, "klarna"sv }) {
            if (val.contains(token, CaseSensitivity::CaseInsensitive))
                return true;
        }
    }
    return false;
}

inline bool is_sensitive_element(Web::DOM::Element& el)
{
    auto const& tag = el.local_name();
    if (tag.is_one_of("iframe"sv, "frame"sv))
        return is_sensitive_frame(el);
    if (!tag.is_one_of("input"sv, "textarea"sv, "select"sv)
        && attr_utf8(el, "role"_utf16_fly_string) != "textbox"sv) {
        return false;
    }
    return is_sensitive_control(el);
}

inline bool has_sensitive_controls(Web::DOM::Document& document)
{
    // Fails closed: very large pages and deep nesting count as sensitive.
    size_t checked = 0;
    bool found = false;
    auto check_root = [&](auto const& self, Web::DOM::Node& root, size_t depth) -> void {
        if (depth > 32) {
            found = true;
            return;
        }
        root.for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
            if (found)
                return Web::TraversalDecision::Break;
            if (++checked > 60000) {
                found = true;
                return Web::TraversalDecision::Break;
            }
            auto* el = as_if<Web::DOM::Element>(node);
            if (!el)
                return Web::TraversalDecision::Continue;
            if (is_sensitive_element(*el)) {
                found = true;
                return Web::TraversalDecision::Break;
            }
            if (auto shadow = el->shadow_root(); shadow && !shadow->is_user_agent_internal())
                self(self, *shadow, depth + 1);
            // Frames in this process are searched too.
            if (auto* frame = as_if<Web::HTML::NavigableContainer>(*el); frame && !found) {
                if (auto content = frame->content_navigable()) {
                    if (auto* local = as_if<Web::HTML::LocalNavigable>(*content)) {
                        if (auto inner = local->active_document())
                            self(self, *inner, depth + 1);
                    }
                }
            }
            return found ? Web::TraversalDecision::Break : Web::TraversalDecision::Continue;
        });
    };
    check_root(check_root, document, 0);
    return found;
}

}
