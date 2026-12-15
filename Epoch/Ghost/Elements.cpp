/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include <Epoch/Article.h>
#include <Epoch/Ghost/Elements.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventNames.h>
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

}
