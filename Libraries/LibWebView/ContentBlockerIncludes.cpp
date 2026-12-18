/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <LibURL/Parser.h>
#include <LibWebView/ContentBlockerIncludes.h>

namespace WebView {

static bool is_valid_include_filename(StringView filename)
{
    if (filename.length() <= ".txt"sv.length() || !filename.ends_with(".txt"sv))
        return false;
    if (!is_ascii_alphanumeric(filename[0]) || filename.contains(".."sv))
        return false;
    return all_of(filename.bytes(), [](u8 byte) {
        return is_ascii_alphanumeric(byte) || byte == '_' || byte == '.' || byte == '-';
    });
}

static bool has_nul_byte(ReadonlyBytes bytes)
{
    return StringView { bytes }.contains('\0');
}

bool content_blocker_include_scheme_allowed(URL::URL const& url)
{
    if (url.scheme() == "https"sv)
        return true;
    if (url.scheme() != "http"sv)
        return false;
    return url.serialized_host().is_one_of("127.0.0.1"sv, "localhost"sv, "[::1]"sv);
}

Optional<StringView> parse_content_blocker_include_line(StringView line)
{
    static constexpr auto prefix = "!#include "sv;
    if (!line.starts_with(prefix))
        return {};

    auto rest = line.substring_view(prefix.length());
    if (rest.ends_with('\r'))
        rest = rest.substring_view(0, rest.length() - 1);
    while (!rest.is_empty() && (rest.ends_with(' ') || rest.ends_with('\t')))
        rest = rest.substring_view(0, rest.length() - 1);

    if (!is_valid_include_filename(rest))
        return {};
    return rest;
}

ErrorOr<Vector<String>> extract_content_blocker_includes(ReadonlyBytes list_bytes)
{
    if (has_nul_byte(list_bytes))
        return Error::from_string_literal("Content blocker list contains NUL byte");

    Vector<String> includes;
    StringView text { list_bytes };
    size_t pos = 0;
    while (pos < text.length()) {
        auto newline = text.find('\n', pos);
        auto end = newline.value_or(text.length());
        auto line = text.substring_view(pos, end - pos);
        if (auto filename = parse_content_blocker_include_line(line); filename.has_value()) {
            auto name = TRY(String::from_utf8(*filename));
            if (!includes.contains_slow(name)) {
                TRY(includes.try_append(move(name)));
                if (includes.size() > maximum_content_blocker_includes)
                    return Error::from_string_literal("Too many content blocker sub-lists");
            }
        }
        if (!newline.has_value())
            break;
        pos = *newline + 1;
    }

    if (!includes.is_empty() && list_bytes.size() > maximum_expanded_content_blocker_list_size)
        return Error::from_string_literal("Content blocker list exceeds maximum expanded size");

    return includes;
}

Optional<URL::URL> resolve_content_blocker_include_url(URL::URL const& base_url, StringView filename)
{
    if (!content_blocker_include_scheme_allowed(base_url) || !is_valid_include_filename(filename))
        return {};

    auto resolved = URL::Parser::basic_parse(filename, base_url);
    if (!resolved.has_value() || !content_blocker_include_scheme_allowed(*resolved))
        return {};

    if (resolved->scheme() != base_url.scheme()
        || resolved->serialized_host() != base_url.serialized_host()
        || resolved->port_or_default() != base_url.port_or_default()
        || resolved->query().has_value()
        || resolved->fragment().has_value()) {
        return {};
    }

    auto base_path = base_url.serialize_path();
    auto resolved_path = resolved->serialize_path();
    auto base_slash = base_path.find_last('/');
    auto resolved_slash = resolved_path.find_last('/');
    if (!base_slash.has_value() || !resolved_slash.has_value())
        return {};
    if (base_path.substring_view(0, *base_slash + 1) != resolved_path.substring_view(0, *resolved_slash + 1))
        return {};

    return resolved;
}

bool content_blocker_include_redirect_allowed(URL::URL const& base_url, URL::URL const& redirect_url)
{
    if (!content_blocker_include_scheme_allowed(redirect_url))
        return false;
    bool scheme_ok = redirect_url.scheme() == base_url.scheme()
        || (base_url.scheme() == "http"sv && redirect_url.scheme() == "https"sv);
    return scheme_ok
        && redirect_url.serialized_host() == base_url.serialized_host()
        && redirect_url.port_or_default() == base_url.port_or_default();
}

ErrorOr<ByteBuffer> expand_content_blocker_includes(ReadonlyBytes top_level_bytes, HashMap<String, ByteBuffer> const& includes)
{
    if (has_nul_byte(top_level_bytes))
        return Error::from_string_literal("Content blocker list contains NUL byte");
    if (top_level_bytes.size() > maximum_expanded_content_blocker_list_size)
        return Error::from_string_literal("Expanded content blocker list exceeds maximum size");

    for (auto const& [_, buffer] : includes) {
        if (has_nul_byte(buffer.bytes()))
            return Error::from_string_literal("Included content blocker list contains NUL byte");
    }

    ByteBuffer expanded;
    auto append_bounded = [&](ReadonlyBytes chunk) -> ErrorOr<void> {
        if (chunk.size() > maximum_expanded_content_blocker_list_size - expanded.size())
            return Error::from_string_literal("Expanded content blocker list exceeds maximum size");
        return expanded.try_append(chunk);
    };

    StringView text { top_level_bytes };
    size_t pos = 0;
    while (pos < text.length()) {
        auto newline = text.find('\n', pos);
        auto end = newline.value_or(text.length());
        auto line = text.substring_view(pos, end - pos);

        if (auto filename = parse_content_blocker_include_line(line); filename.has_value()) {
            auto key = TRY(String::from_utf8(*filename));
            auto included = includes.get(key);
            if (!included.has_value())
                return Error::from_string_literal("Missing included content blocker sub-list");

            auto sub_bytes = included->bytes();
            TRY(append_bounded(sub_bytes));
            if (newline.has_value() && !sub_bytes.is_empty() && sub_bytes[sub_bytes.size() - 1] != '\n')
                TRY(append_bounded("\n"sv.bytes()));
        } else {
            TRY(append_bounded(line.bytes()));
            if (newline.has_value())
                TRY(append_bounded("\n"sv.bytes()));
        }

        if (!newline.has_value())
            break;
        pos = *newline + 1;
    }

    return expanded;
}

}
