/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <Epoch/Article.h>
#include <Epoch/Ghost/Elements.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/DOM/NodeList.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/HTMLFormElement.h>
#include <LibWeb/HTML/HTMLTextAreaElement.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>

namespace Epoch {

// A task may inspect only these controls. Do not copy form values (including
// search terms), inspect frames, evaluate page scripts or issue selectors.
static StringView task_kind(Web::HTML::HTMLElement& element)
{
    auto const& tag = element.local_name();
    if (tag.is_one_of("h1"sv, "h2"sv, "h3"sv))
        return "section"sv;
    if (tag == "a"sv && !element.has_attribute(Web::HTML::AttributeNames::download))
        return "link"sv;
    if (tag == "summary"sv) {
        auto details = element.parent_element();
        if (details && details->local_name() == "details"sv && details->first_element_child().ptr() == &element && !details->has_attribute(Web::HTML::AttributeNames::open))
            return "reveal"sv;
    }
    if (auto* input = as_if<Web::HTML::HTMLInputElement>(element); input
        && input->type_state() == Web::HTML::HTMLInputElement::TypeAttributeState::Search
        && element.is_mutable() && !element.is_disabled_form_control() && input->value().is_empty())
        return "search"sv;
    return {};
}

static String search_label(Web::DOM::Element& input)
{
    for (auto const& key : { "aria-label"_utf16_fly_string, Web::HTML::AttributeNames::placeholder }) {
        auto text = input.attribute(key);
        if (!text.has_value() || !text->length_in_code_units() || text->length_in_code_units() > 160)
            continue;
        auto name = text->utf16_view().to_utf8(AllowLonelySurrogates::No);
        if (!name.is_error())
            return name.release_value();
    }
    return "Search"_string;
}

static bool perform_task_action(Web::HTML::HTMLElement& element, JsonObject const& target)
{
    auto kind = target.get_string("kind"sv).value_or(String {});
    // A link is resolved again in the live document. After this check the
    // browser navigates directly to the reviewed URL, never via an onclick.
    if (kind == "link"sv)
        return true;
    Web::DOM::Element::ScrollIntoViewOptions options;
    options.block = Web::DOM::Element::ScrollLogicalPosition::Center;
    options.inline_ = Web::DOM::Element::ScrollLogicalPosition::Nearest;
    options.behavior = Web::DOM::Element::ScrollBehavior::Instant;
    element.scroll_into_view(options, nullptr);
    if (kind == "section"sv)
        return true;
    Web::HTML::TemporaryExecutionContext execution { element.document().relevant_settings_object() };
    if (kind == "reveal"sv) {
        GC::Ptr<Web::DOM::Element> details = element.parent_element();
        if (!details)
            return false;
        element.click();
        return details->is_connected() && details->has_attribute(Web::HTML::AttributeNames::open);
    }
    if (kind != "search"sv)
        return false;
    auto* input = as_if<Web::HTML::HTMLInputElement>(element);
    auto value = target.get_string("value"sv);
    if (!input || !value.has_value() || value->is_empty() || value->bytes().size() > 640)
        return false;
    auto text = Utf16String::from_utf8(*value);
    if (input->set_value(text.utf16_view()).is_exception() || input->value() != text)
        return false;
    // The site can observe the text, but no Enter key, form submit or trusted
    // browser activation accompanies an insertion.
    auto event = Web::DOM::Event::create(input->document().relevant_settings_object(), Web::HTML::EventNames::input, { .bubbles = true, .composed = true });
    event->set_is_trusted(false);
    input->dispatch_event(*event);
    return input->is_connected() && input->value() == text;
}

void task_document(Web::Page& page, StringView command, StringBuilder& output)
{
    if (!page.has_local_traversable() || command.length() > 16 * KiB)
        return;
    auto document = page.local_traversable()->active_document();
    if (!document || !document->is_fully_active() || !document->body() || !document->window() || document->serialized_url().bytes().size() > 4096)
        return;
    auto current = document->id();
    Optional<JsonObject> target;
    if (command != "inspect"sv) {
        auto value = JsonValue::from_string(command);
        if (value.is_error() || !value.value().is_object())
            return;
        target = value.value().as_object();
        if (target->get_u64("namespace"sv) != current.namespace_id || target->get_u64("doc"sv) != current.local_id
            || target->get_string("url"sv) != document->serialized_url())
            return;
    }

    JsonArray rows;
    GC::Ptr<Web::HTML::HTMLElement> selected;
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);
    {
        Web::Layout::ForcedReadScope read { *document };
        if (has_sensitive_fields(*document, read)) {
            output.append(R"({"sensitive":true})"sv);
            return;
        }
        size_t visited = 0;
        auto walk = [&](auto& self, Web::DOM::Node& node, size_t depth, StringBuilder* label) -> void {
            if (depth > 96)
                return;
            auto* layout = node.layout_node(read);
            auto const* style = as_if<Web::Layout::NodeWithStyle>(layout);
            if (style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden || style->visibility() != Web::CSS::Visibility::Visible))
                return;
            if (auto* text = as_if<Web::DOM::Text>(node)) {
                if (!label || !layout || !layout->parent() || !layout->has_style_or_parent_with_style() || layout->parent()->visibility() != Web::CSS::Visibility::Visible)
                    return;
                auto part = text->data().utf16_view();
                if (part.length_in_code_units() > 160 || label->length() > 800) {
                    if (label->length() <= 800)
                        label->append_repeated(' ', 801);
                    return;
                }
                auto decoded = part.to_utf8(AllowLonelySurrogates::No);
                if (!decoded.is_error())
                    label->append(decoded.value());
                return;
            }
            auto* element = as_if<Web::HTML::HTMLElement>(node);
            if (!element)
                return;
            auto const& tag = element->local_name();
            if (tag.is_one_of("textarea"sv, "select"sv, "button"sv, "script"sv, "style"sv, "template"sv, "noscript"sv, "iframe"sv, "dialog"sv)
                || element->has_attribute(Web::HTML::AttributeNames::contenteditable)
                || element->has_attribute(Web::HTML::AttributeNames::hidden)
                || element->has_attribute(Web::HTML::AttributeNames::inert)
                || element->get_attribute("aria-hidden"_utf16_fly_string) == "true"sv)
                return;
            auto kind = style ? task_kind(*element) : StringView {};
            StringBuilder title;
            auto* child_label = kind.is_empty() ? label : &title;
            for (auto* child = node.first_child(); child; child = child->next_sibling()) {
                if (++visited > 60000 || rows.size() >= 160 || selected)
                    break;
                self(self, *child, depth + 1, child_label);
            }
            if (kind.is_empty() || selected || rows.size() >= 160 || title.length() > 800 || visited > 60000)
                return;
            auto text = kind == "search"sv ? search_label(*element) : title.to_string_without_validation();
            if (text.bytes_as_string_view().trim_whitespace().is_empty() || element->bounding_client_rect_assuming_layout_clean().is_empty())
                return;
            if (label && label->length() <= 800 && kind != "search"sv)
                label->append(text);
            String link;
            if (kind == "link"sv) {
                auto href = element->attribute(Web::HTML::AttributeNames::href);
                if (!href.has_value() || href->length_in_code_units() > 2048)
                    return;
                auto url = document->encoding_parse_url(href->utf16_view());
                if (!url.has_value() || !url->scheme().is_one_of("https"sv, "http"sv) || url->includes_credentials() || url->serialize().bytes().size() > 2048)
                    return;
                link = url->serialize();
            }
            auto id = element->unique_id().value();
            if (target.has_value()) {
                if (target->get_integer<i64>("node"sv) == id && target->get_string("kind"sv) == kind
                    && target->get_string("label"sv) == text && (kind != "link"sv || target->get_string("href"sv) == link))
                    selected = element;
                return;
            }
            JsonObject row;
            row.set("node"sv, id);
            row.set("kind"sv, MUST(String::from_utf8(kind)));
            row.set("label"sv, move(text));
            if (!link.is_empty())
                row.set("href"sv, move(link));
            rows.must_append(move(row));
        };
        walk(walk, *document->body(), 0, nullptr);
    }
    if (target.has_value()) {
        auto applied = selected && perform_task_action(*selected, *target);
        output.append(applied ? R"({"applied":true})"sv : R"({"applied":false})"sv);
        return;
    }
    JsonObject result;
    result.set("namespace"sv, current.namespace_id);
    result.set("doc"sv, current.local_id);
    result.set("controls"sv, move(rows));
    append_article(page, output, false, move(result));
}

namespace {

static bool contains_payment_token(StringView value)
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

static String attr_utf8(Web::DOM::Element const& el, Utf16FlyString const& name)
{
    auto attr = el.attribute(name);
    if (!attr.has_value() || attr->length_in_code_units() > 256)
        return {};
    auto utf8 = attr->utf16_view().to_utf8(AllowLonelySurrogates::No);
    if (utf8.is_error())
        return {};
    return utf8.release_value();
}

static bool is_sensitive_label(Web::HTML::HTMLElement& el)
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

static bool is_sensitive_control(Web::DOM::Element& el)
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

static String control_label(Web::DOM::Element const& el, StringBuilder& text_content)
{
    for (auto const& attr_name : {
             "aria-label"_utf16_fly_string,
             Web::HTML::AttributeNames::placeholder,
             Web::HTML::AttributeNames::value,
             Web::HTML::AttributeNames::name,
             Web::HTML::AttributeNames::title,
         }) {
        if (attr_name == Web::HTML::AttributeNames::value) {
            if (auto* inp = as_if<Web::HTML::HTMLInputElement>(el)) {
                auto st = inp->type_state();
                if (st != Web::HTML::HTMLInputElement::TypeAttributeState::SubmitButton
                    && st != Web::HTML::HTMLInputElement::TypeAttributeState::Button
                    && st != Web::HTML::HTMLInputElement::TypeAttributeState::ResetButton)
                    continue;
            }
        }
        auto val = attr_utf8(el, attr_name);
        if (!val.bytes_as_string_view().trim_whitespace().is_empty())
            return val;
    }
    auto text = text_content.to_string_without_validation();
    if (!text.bytes_as_string_view().trim_whitespace().is_empty())
        return MUST(String::from_utf8(text.bytes_as_string_view().trim_whitespace()));
    return {};
}

static String element_text_label(Web::DOM::Node& root)
{
    StringBuilder sb;
    size_t count = 0;
    root.for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
        if (++count > 200 || sb.length() > 160)
            return Web::TraversalDecision::Break;
        if (auto* t = as_if<Web::DOM::Text>(node)) {
            auto u = t->data().utf16_view().to_utf8(AllowLonelySurrogates::No);
            if (!u.is_error()) {
                if (!sb.is_empty())
                    sb.append(' ');
                sb.append(u.value().bytes_as_string_view().trim_whitespace());
            }
        }
        return Web::TraversalDecision::Continue;
    });
    return control_label(*as_if<Web::DOM::Element>(root), sb);
}

static Web::DOM::Element* associated_form(Web::DOM::Document& document, Web::DOM::Element& el)
{
    if (el.local_name() == "form"sv)
        return &el;
    auto form_id = attr_utf8(el, Web::HTML::AttributeNames::form);
    if (!form_id.is_empty()) {
        auto id_utf16 = Utf16FlyString::from_utf8(form_id);
        if (auto by_id = document.get_element_by_id(id_utf16); by_id && by_id->local_name() == "form"sv)
            return by_id.ptr();
    }
    for (GC::Ptr<Web::DOM::Element> parent = el.parent_element(); parent; parent = parent->parent_element()) {
        if (parent->local_name() == "form"sv)
            return parent.ptr();
    }
    return nullptr;
}

static bool control_submits_form(Web::DOM::Document& document, Web::DOM::Element& el, String& out_method)
{
    out_method = {};
    auto tag = el.local_name();
    if (auto* inp = as_if<Web::HTML::HTMLInputElement>(el)) {
        auto st = inp->type_state();
        if (st != Web::HTML::HTMLInputElement::TypeAttributeState::SubmitButton
            && st != Web::HTML::HTMLInputElement::TypeAttributeState::ImageButton)
            return false;
    } else if (tag == "button"sv) {
        auto type = attr_utf8(el, Web::HTML::AttributeNames::type);
        if (type.equals_ignoring_ascii_case("button"sv) || type.equals_ignoring_ascii_case("reset"sv))
            return false;
        if (!associated_form(document, el))
            return false;
    } else if (tag == "form"sv) {
        // Explicit submit action on a form element itself.
    } else {
        return false;
    }
    auto fm = attr_utf8(el, Web::HTML::AttributeNames::formmethod);
    if (!fm.is_empty()) {
        out_method = fm.equals_ignoring_ascii_case("post"sv) ? "post"_string : "get"_string;
        return true;
    }
    if (auto* form = associated_form(document, el)) {
        auto m = attr_utf8(*form, Web::HTML::AttributeNames::method);
        out_method = m.equals_ignoring_ascii_case("post"sv) ? "post"_string : "get"_string;
    } else {
        out_method = "get"_string;
    }
    return true;
}

static bool is_web_link(Web::DOM::Document& document, Web::HTML::HTMLElement const& el)
{
    auto href = el.attribute(Web::HTML::AttributeNames::href);
    if (!href.has_value() || href->length_in_code_units() > 2048 || el.has_attribute(Web::HTML::AttributeNames::download))
        return false;
    auto url = document.encoding_parse_url(href->utf16_view());
    return url.has_value() && url->scheme().is_one_of("http"sv, "https"sv) && !url->includes_credentials();
}

static bool is_interactive_agent_tag(Web::DOM::Document& document, Web::HTML::HTMLElement const& el)
{
    auto const& tag = el.local_name();
    if (tag.is_one_of("button"sv, "input"sv, "textarea"sv, "select"sv, "summary"sv))
        return true;
    if (tag == "a"sv)
        return is_web_link(document, el);
    auto role = attr_utf8(el, "role"_utf16_fly_string);
    return role.is_one_of("button"sv, "link"sv, "checkbox"sv, "radio"sv, "textbox"sv);
}

static Web::HTML::HTMLElement* find_element_by_ref(Web::DOM::Document& document, i64 ref_id, Web::Layout::BegunRead const& read)
{
    Web::HTML::HTMLElement* found = nullptr;
    size_t visited = 0;
    document.body()->for_each_in_inclusive_subtree([&](Web::DOM::Node& node) {
        if (++visited > 60000)
            return Web::TraversalDecision::Break;
        auto* el = as_if<Web::HTML::HTMLElement>(node);
        if (!el || el->unique_id().value() != ref_id)
            return Web::TraversalDecision::Continue;
        if (!el->layout_node(read))
            return Web::TraversalDecision::Break;
        found = el;
        return Web::TraversalDecision::Break;
    });
    return found;
}

static void scroll_center(Web::HTML::HTMLElement& el)
{
    Web::DOM::Element::ScrollIntoViewOptions options;
    options.block = Web::DOM::Element::ScrollLogicalPosition::Center;
    options.inline_ = Web::DOM::Element::ScrollLogicalPosition::Nearest;
    options.behavior = Web::DOM::Element::ScrollBehavior::Instant;
    el.scroll_into_view(options, nullptr);
}

} // namespace

void agent_document(Web::Page& page, StringView operation, StringBuilder& output)
{
    auto reply_err = [&](StringView msg) {
        JsonObject err;
        err.set("ok"sv, false);
        err.set("message"sv, MUST(String::from_utf8(msg)));
        output.append(err.serialized());
    };
    if (!page.has_local_traversable() || operation.length() > 16 * KiB)
        return reply_err("Page is unavailable."sv);
    auto document = page.local_traversable()->active_document();
    if (!document || !document->is_fully_active() || !document->body() || !document->window()
        || document->serialized_url().bytes().size() > 4096)
        return reply_err("Document is not active."sv);

    auto parsed = JsonValue::from_string(operation);
    if (parsed.is_error() || !parsed.value().is_object())
        return reply_err("Invalid agent request."sv);
    auto const& req = parsed.value().as_object();
    auto doc_origin = document->url().origin().serialize();
    if (auto expected = req.get_string("expectedOrigin"sv); expected.has_value() && !expected->is_empty() && *expected != doc_origin)
        return reply_err("The page moved to another site."sv);

    auto op = req.get_string("op"sv).value_or("read"_string);
    document->update_layout(Web::DOM::UpdateLayoutReason::Debugging);

    if (op == "read"sv) {
        JsonArray controls;
        bool include_text = req.get_bool("includeText"sv).value_or(false);
        {
            Web::Layout::ForcedReadScope read { *document };
            size_t visited = 0;
            auto walk = [&](auto& self, Web::DOM::Node& node, size_t depth) -> void {
                if (depth > 96 || visited > 60000 || controls.size() >= 160)
                    return;
                auto* layout = node.layout_node(read);
                auto const* style = as_if<Web::Layout::NodeWithStyle>(layout);
                if (style && (style->opacity() == 0 || style->content_visibility() == Web::CSS::ContentVisibility::Hidden || style->visibility() != Web::CSS::Visibility::Visible))
                    return;
                auto* el = as_if<Web::HTML::HTMLElement>(node);
                if (!el)
                    return;
                auto const& tag = el->local_name();
                if (tag.is_one_of("script"sv, "style"sv, "template"sv, "noscript"sv, "iframe"sv, "dialog"sv)
                    || el->has_attribute(Web::HTML::AttributeNames::hidden)
                    || el->has_attribute(Web::HTML::AttributeNames::inert)
                    || attr_utf8(*el, "aria-hidden"_utf16_fly_string) == "true"sv)
                    return;
                if (is_interactive_agent_tag(*document, *el) && !el->bounding_client_rect_assuming_layout_clean().is_empty()) {
                    bool sensitive = is_sensitive_control(*el);
                    String method;
                    bool submits = !sensitive && control_submits_form(*document, *el, method);
                    JsonObject row;
                    row.set("ref"sv, el->unique_id().value());
                    auto tag_utf8 = tag.view().to_utf8(AllowLonelySurrogates::No);
                    row.set("tag"sv, tag_utf8.is_error() ? String {} : tag_utf8.release_value());
                    row.set("label"sv, element_text_label(*el));
                    if (auto* inp = as_if<Web::HTML::HTMLInputElement>(*el))
                        row.set("type"sv, attr_utf8(*inp, Web::HTML::AttributeNames::type));
                    else if (tag == "a"sv) {
                        auto href = el->attribute(Web::HTML::AttributeNames::href);
                        if (href.has_value() && href->length_in_code_units() <= 2048) {
                            if (auto target_url = document->encoding_parse_url(href->utf16_view()); target_url.has_value()
                                && target_url->scheme().is_one_of("http"sv, "https"sv) && !target_url->includes_credentials())
                                row.set("href"sv, target_url->serialize());
                        }
                    }
                    if (submits) {
                        row.set("submits"sv, true);
                        row.set("method"sv, move(method));
                    }
                    if (sensitive)
                        row.set("sensitive"sv, true);
                    controls.must_append(move(row));
                }
                for (auto* child = node.first_child(); child; child = child->next_sibling()) {
                    if (++visited > 60000 || controls.size() >= 160)
                        break;
                    self(self, *child, depth + 1);
                }
            };
            walk(walk, *document->body(), 0);
        }
        JsonObject result;
        result.set("ok"sv, true);
        result.set("origin"sv, doc_origin);
        auto doc_title = document->title();
        auto title_utf8 = doc_title.utf16_view().to_utf8(AllowLonelySurrogates::No);
        result.set("title"sv, title_utf8.is_error() ? String {} : title_utf8.release_value());
        result.set("controls"sv, move(controls));
        if (include_text) {
            append_article(page, output, false, move(result));
        } else {
            result.set("url"sv, document->serialized_url());
            output.append(result.serialized());
        }
        return;
    }

    auto ref_id = req.get_integer<i64>("ref"sv);
    if (!ref_id.has_value())
        return reply_err("Choose an element ref first."sv);

    GC::Ptr<Web::HTML::HTMLElement> target;
    bool hidden_or_disabled = false;
    bool sensitive = false;
    bool submits = false;
    String method;
    String label;
    {
        Web::Layout::ForcedReadScope read { *document };
        target = find_element_by_ref(*document, *ref_id, read);
        if (target) {
            auto const* style = target->layout_node(read);
            if (!style || style->opacity() == 0 || style->visibility() != Web::CSS::Visibility::Visible
                || target->bounding_client_rect_assuming_layout_clean().is_empty()
                || target->has_attribute(Web::HTML::AttributeNames::hidden)
                || target->has_attribute(Web::HTML::AttributeNames::inert)
                || target->is_disabled_form_control())
                hidden_or_disabled = true;
            sensitive = is_sensitive_control(*target);
            submits = control_submits_form(*document, *target, method);
            label = element_text_label(*target);
        }
    }
    if (!target || hidden_or_disabled)
        return reply_err("That control is no longer available on the page."sv);

    if (op == "click"sv) {
        if (sensitive) {
            JsonObject res;
            res.set("ok"sv, false);
            res.set("sensitiveField"sv, true);
            res.set("message"sv, "Sensitive fields require the owner to take control."_string);
            output.append(res.serialized());
            return;
        }
        // The href may have changed since the read: follow web links only.
        if (target->local_name() == "a"sv && !is_web_link(*document, *target))
            return reply_err("That link can't be followed."sv);
        if (submits && req.get_bool("allowSubmit"sv) != true) {
            JsonObject res;
            res.set("ok"sv, false);
            res.set("needsSubmitApproval"sv, true);
            res.set("button"sv, label.is_empty() ? "Submit"_string : label);
            res.set("method"sv, method);
            output.append(res.serialized());
            return;
        }
        scroll_center(*target);
        Web::HTML::TemporaryExecutionContext execution { document->relevant_settings_object() };
        target->click();
        JsonObject res;
        res.set("ok"sv, true);
        res.set("url"sv, document->serialized_url());
        output.append(res.serialized());
        return;
    }

    if (op == "type"sv) {
        if (sensitive) {
            JsonObject res;
            res.set("ok"sv, false);
            res.set("sensitiveField"sv, true);
            res.set("message"sv, "Sensitive fields require the owner to take control."_string);
            output.append(res.serialized());
            return;
        }
        auto text = req.get_string("text"sv);
        if (!text.has_value() || text->bytes().size() > 4096)
            return reply_err("Provide text up to 4 KiB."sv);
        scroll_center(*target);
        Web::HTML::TemporaryExecutionContext execution { document->relevant_settings_object() };
        auto value_utf16 = Utf16String::from_utf8(*text);
        if (auto* input = as_if<Web::HTML::HTMLInputElement>(*target)) {
            if (!input->is_mutable() || input->type_state() == Web::HTML::HTMLInputElement::TypeAttributeState::FileUpload)
                return reply_err("That input cannot be edited."sv);
            if (input->set_value(value_utf16.utf16_view()).is_exception())
                return reply_err("Couldn't set input text."sv);
        } else if (auto* textarea = as_if<Web::HTML::HTMLTextAreaElement>(*target)) {
            if (!textarea->is_mutable())
                return reply_err("That field cannot be edited."sv);
            textarea->select_all();
            textarea->handle_insert("insertText"_utf16_fly_string, value_utf16.utf16_view());
        } else {
            return reply_err("Target element is not a text input."sv);
        }
        auto& settings = document->relevant_settings_object();
        auto input_ev = Web::DOM::Event::create(settings, Web::HTML::EventNames::input, { .bubbles = true, .composed = true });
        input_ev->set_is_trusted(false);
        target->dispatch_event(*input_ev);
        auto change_ev = Web::DOM::Event::create(settings, Web::HTML::EventNames::change, { .bubbles = true });
        change_ev->set_is_trusted(false);
        target->dispatch_event(*change_ev);
        JsonObject res;
        res.set("ok"sv, true);
        output.append(res.serialized());
        return;
    }

    if (op == "submit"sv) {
        if (req.get_bool("allowSubmit"sv) != true) {
            JsonObject res;
            res.set("ok"sv, false);
            res.set("needsSubmitApproval"sv, true);
            res.set("button"sv, label.is_empty() ? "Submit"_string : label);
            res.set("method"sv, method.is_empty() ? "post"_string : method);
            output.append(res.serialized());
            return;
        }
        // Only the button the Yes card named: never another submit button of the same form.
        if (!submits || target->local_name() == "form"sv)
            return reply_err("Choose the form's submit button."sv);
        scroll_center(*target);
        Web::HTML::TemporaryExecutionContext execution { document->relevant_settings_object() };
        target->click();
        JsonObject res;
        res.set("ok"sv, true);
        res.set("url"sv, document->serialized_url());
        output.append(res.serialized());
        return;
    }

    reply_err("Unknown agent operation."sv);
}

}
