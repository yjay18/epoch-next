/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/JsonObject.h>
#include <AK/Memory.h>
#include <AK/ScopeGuard.h>
#include <AK/UnicodeUtils.h>
#include <Epoch/DocumentCheck.h>
#include <Epoch/Logins/Elements.h>
#include <LibURL/Host.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/FormControlInfrastructure.h>
#include <LibWeb/HTML/HTMLFormElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/LocalTraversableNavigable.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Layout/Node.h>
#include <LibWeb/Page/Page.h>

namespace Epoch {

using Input = Web::HTML::HTMLInputElement;
using Type = Input::TypeAttributeState;

static bool attribute_has(Input const& input, Utf16FlyString const& name, std::initializer_list<StringView> words)
{
    auto value = input.attribute(name);
    if (!value.has_value() || value->length_in_code_units() > 256)
        return false;
    auto text = value->utf16_view().to_utf8(AllowLonelySurrogates::No);
    if (text.is_error())
        return false;
    for (auto word : words) {
        if (text.value().bytes_as_string_view().contains(word, CaseSensitivity::CaseInsensitive))
            return true;
    }
    return false;
}

// A layout box with area, its own visibility, and no transparent or skipped ancestor.
static bool visible(Input& input, Web::Layout::BegunRead const& read)
{
    Web::Layout::NodeWithStyle const* style = input.layout_node(read);
    if (!style || style->opacity() == 0 || style->visibility() != Web::CSS::Visibility::Visible
        || input.bounding_client_rect_assuming_layout_clean().is_empty())
        return false;
    for (auto* ancestor = input.parent(); ancestor; ancestor = ancestor->parent()) {
        auto const* outer = as_if<Web::Layout::NodeWithStyle>(ancestor->layout_node(read));
        if (outer && (outer->opacity() == 0 || outer->content_visibility() == Web::CSS::ContentVisibility::Hidden))
            return false;
    }
    return true;
}

static bool text_like(Input const& input)
{
    return input.type_state() == Type::Text || input.type_state() == Type::Email || input.type_state() == Type::Telephone;
}

static bool account_field(Input const& input)
{
    if (input.type_state() != Type::Text && input.type_state() != Type::Email)
        return false;
    return input.type_state() == Type::Email
        || attribute_has(input, Web::HTML::AttributeNames::autocomplete, { "username"sv, "email"sv })
        || attribute_has(input, Web::HTML::AttributeNames::name, { "user"sv, "email"sv, "login"sv })
        || attribute_has(input, Web::HTML::AttributeNames::id, { "user"sv, "email"sv, "login"sv });
}

static bool fill(Input& input, StringView text)
{
    Web::HTML::TemporaryExecutionContext execution { input.document().relevant_settings_object() };
    auto value = Utf16String::from_utf8(text);
    if (input.set_value(value.utf16_view()).is_exception())
        return false;
    // The site observes the text like typing, but nothing submits the form.
    auto& settings = input.document().relevant_settings_object();
    input.dispatch_event(Web::DOM::Event::create(settings, Web::HTML::EventNames::input, { .bubbles = true, .composed = true }));
    input.dispatch_event(Web::DOM::Event::create(settings, Web::HTML::EventNames::change, { .bubbles = true }));
    return true;
}

void fill_login(Web::Page& page, StringView command, StringBuilder& output)
{
    StringView filled = "none"sv;
    ScopeGuard answer = [&] { output.appendff(R"({{"filled":"{}"}})", filled); };
    if (!page.has_local_traversable() || command.length() > 16 * KiB)
        return;
    // The top-level document only: a frame's fields never receive a login.
    auto document = page.local_traversable()->active_document();
    if (!document || !document->is_fully_active() || !document->window() || document->design_mode_enabled_state())
        return;
    auto parsed = JsonValue::from_string(command);
    if (parsed.is_error() || !parsed.value().is_object())
        return;
    auto const& query = parsed.value().as_object();
    auto id = document->id();
    if (query.get_u64("namespace"sv) != id.namespace_id || query.get_u64("doc"sv) != id.local_id
        || query.get_string("url"sv) != document->serialized_url())
        return;
    auto username = query.get_string("username"sv).value_or(String {});
    auto password = query.get_string("password"sv);
    if (!password.has_value() || password->is_empty())
        return;

    GC::Ptr<Input> password_field;
    GC::Ptr<Input> username_field;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    {
        Web::Layout::ForcedReadScope read { *document };
        Input* focused = document->focused_area() ? as_if<Input>(*document->focused_area()) : nullptr;
        Vector<Input*> fields;
        bool any_password = false;
        size_t visited = 0;
        document->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
            if (++visited > 60000)
                return Web::TraversalDecision::Break;
            if (auto* input = as_if<Input>(node); input && visible(*input, read)) {
                fields.append(input);
                any_password |= input->type_state() == Type::Password;
            }
            return Web::TraversalDecision::Continue;
        });
        auto usable_password = [](Input const& input) {
            return input.type_state() == Type::Password && input.is_mutable()
                && !attribute_has(input, Web::HTML::AttributeNames::autocomplete, { "new-password"sv });
        };
        if (focused && fields.contains_slow(focused) && usable_password(*focused))
            password_field = focused;
        for (size_t i = 0; !password_field && i < fields.size(); ++i) {
            if (usable_password(*fields[i]))
                password_field = fields[i];
        }
        if (password_field && !username.is_empty()) {
            auto form = password_field->form();
            auto index = fields.find_first_index(password_field.ptr()).value();
            Input* nearest = nullptr;
            for (size_t i = index; i-- > 0;) {
                auto& field = *fields[i];
                if (!text_like(field) || !field.is_mutable() || (form && field.form() != form))
                    continue;
                if (attribute_has(field, Web::HTML::AttributeNames::autocomplete, { "username"sv, "email"sv })) {
                    nearest = &field;
                    break;
                }
                if (!nearest)
                    nearest = &field;
            }
            username_field = nearest;
        } else if (!any_password && !username.is_empty()) {
            // Email-first sign-in: an account field and no password field yet.
            auto account = [](Input const& field) { return field.is_mutable() && account_field(field); };
            if (focused && fields.contains_slow(focused) && account(*focused))
                username_field = focused;
            for (size_t i = 0; !username_field && i < fields.size(); ++i) {
                if (account(*fields[i]))
                    username_field = fields[i];
            }
        }
    }
    bool wrote_username = username_field && fill(*username_field, username);
    bool wrote_password = password_field && fill(*password_field, *password);
    filled = wrote_username && wrote_password ? "both"sv : wrote_password ? "password"sv : wrote_username ? "username"sv : "none"sv;
}

void observe_submitted_form(Web::HTML::HTMLFormElement& form)
{
    auto& document = form.document();
    if (!document.is_fully_active() || !document.navigable() || !document.navigable()->is_top_level_traversable()
        || document.design_mode_enabled_state() || !document.window())
        return;
    // Only offer to save after the owner clicked or typed on this page, so a page
    // submitting script-set values by itself cannot raise the prompt.
    if (!document.window()->has_transient_activation())
        return;

    if (auto method = form.attribute(Web::HTML::AttributeNames::method); method.has_value()) {
        if (method->utf16_view().equals_ignoring_ascii_case("dialog"sv))
            return;
    }

    auto url = document.url();
    if (url.includes_credentials() || !url.host().has_value())
        return;
    bool eligible_url = url.scheme() == "https"sv
        || (url.scheme() == "http"sv && url.host()->is_loopback_or_localhost());
    if (!eligible_url)
        return;

    auto controls = Web::HTML::form_submittable_elements(form);
    Vector<Input*> inputs;
    for (auto const& element : controls) {
        auto* input = as_if<Input>(*element);
        if (!input || input->type_state() == Type::Hidden || !input->enabled())
            continue;
        inputs.append(input);
    }

    Input* password_field = nullptr;
    Optional<size_t> password_index;
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto* input = inputs[i];
        if (input->type_state() != Type::Password || input->value().is_empty())
            continue;
        if (attribute_has(*input, Web::HTML::AttributeNames::autocomplete, { "one-time-code"sv, "cc-"sv }))
            continue;
        if (attribute_has(*input, Web::HTML::AttributeNames::autocomplete, { "new-password"sv })) {
            password_field = input;
            password_index = i;
            break;
        }
        password_field = input;
        password_index = i;
    }
    if (!password_field)
        return;

    auto is_non_password_sensitive = [](Input const& input) {
        return attribute_has(input, Web::HTML::AttributeNames::autocomplete, { "one-time-code"sv, "cc-"sv });
    };

    Input* username_field = nullptr;
    auto find_username = [&](size_t start, size_t end) {
        Input* fallback = nullptr;
        for (size_t i = end; i-- > start;) {
            auto* input = inputs[i];
            if (!text_like(*input) || input->value().is_empty() || is_non_password_sensitive(*input))
                continue;
            if (attribute_has(*input, Web::HTML::AttributeNames::autocomplete, { "username"sv, "email"sv })) {
                username_field = input;
                return;
            }
            if (account_field(*input) && !fallback)
                fallback = input;
        }
        if (fallback) {
            username_field = fallback;
            return;
        }
        for (size_t i = end; i-- > start;) {
            auto* input = inputs[i];
            if (text_like(*input) && !input->value().is_empty() && !is_non_password_sensitive(*input)) {
                username_field = input;
                return;
            }
        }
    };
    find_username(0, *password_index);
    if (!username_field)
        find_username(*password_index + 1, inputs.size());

    String username;
    if (username_field) {
        auto raw_username = username_field->value();
        auto view = raw_username.utf16_view();
        if (view.length_in_code_points() > 256)
            return;
        auto utf8 = view.to_utf8(AllowLonelySurrogates::No);
        if (utf8.is_error())
            return;
        username = utf8.release_value();
    }

    auto pw_utf16 = password_field->value();
    auto pw_view = pw_utf16.utf16_view();
    size_t pw_code_points = 0;
    ByteBuffer password_bytes;
    ScopeGuard wipe = [&] { secure_zero(password_bytes.data(), password_bytes.size()); };
    for (auto code_point : pw_view) {
        if ((code_point >= 0xD800 && code_point <= 0xDFFF) || ++pw_code_points > 1024)
            return;
        if (AK::UnicodeUtils::code_point_to_utf8(code_point, [&](char byte) {
                password_bytes.append(static_cast<u8>(byte));
            })
            < 0)
            return;
        if (password_bytes.size() > 4096)
            return;
    }
    if (password_bytes.is_empty())
        return;

    document.page().client().page_did_submit_password_form(document.id(), url, username, move(password_bytes));
}

}
