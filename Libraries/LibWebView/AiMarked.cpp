/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <AK/NeverDestroyed.h>
#include <Epoch/Epoch.h>
#include <LibCore/File.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/ContentBlocking.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/AiMarked.h>
#include <LibWebView/Application.h>
#include <LibWebView/Settings.h>

namespace WebView {

static constexpr auto AI_MARKED_UUID = "epoch-ai-marked"sv;
static constexpr auto AI_MARKED_SCRIPT_URL = "epoch-ai-marked://ai-marked-page.js"sv;
static constexpr auto AI_MARKED_DISABLE_SOURCE = "(function(_cfg,_check,_ins,clearUserCSS){if(globalThis.__epochAiMarkedState)globalThis.__epochAiMarkedState.disable();else if(typeof clearUserCSS==='function')clearUserCSS();})"sv;

static Optional<String const&> ai_marked_page_script_source()
{
    static NeverDestroyed<ByteString> s_cached_root;
    static NeverDestroyed<Optional<String>> s_cached_source;

    if (*s_cached_root != s_ladybird_resource_root) {
        *s_cached_root = s_ladybird_resource_root;
        *s_cached_source = {};

        auto path = LexicalPath::join(s_ladybird_resource_root, "ladybird"sv, "epoch"sv, "ai-marked-page.js"sv).string();
        if (auto file = Core::File::open(path, Core::File::OpenMode::Read); !file.is_error()) {
            if (auto bytes = file.value()->read_until_eof(); !bytes.is_error()) {
                if (auto text = String::from_utf8(bytes.value()); !text.is_error())
                    *s_cached_source = text.release_value();
            }
        }
    }

    if (!s_cached_source->has_value())
        return {};
    return s_cached_source->value();
}

Optional<String> ai_marked_site_for_link(URL::URL const& url)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv))
        return {};

    auto unwrapped = Epoch::ai_marked_unwrap_url(url.serialize());
    auto parsed = URL::Parser::basic_parse(unwrapped);
    if (!parsed.has_value() || !parsed->scheme().is_one_of("http"sv, "https"sv) || !parsed->host().has_value() || parsed->host()->is_empty_host())
        return {};

    auto normalize_host = [](StringView candidate) -> Optional<String> {
        while (candidate.ends_with('.'))
            candidate = candidate.substring_view(0, candidate.length() - 1);
        if (candidate.is_empty())
            return {};
        return candidate.to_ascii_lowercase_string();
    };

    if (auto registrable = parsed->host()->registrable_domain(); registrable.has_value()) {
        if (auto normalized = normalize_host(*registrable); normalized.has_value())
            return normalized;
    }

    return normalize_host(MUST(String::from_utf8(parsed->serialized_host())));
}

Optional<String> ai_marked_policy_json_for_document(URL::URL const& frame_url, URL::URL const& top_url)
{
    if (!Application::the().content_blocking_enabled() || !Application::settings().content_blocker_hide_ai_marked_content())
        return {};

    if (!frame_url.scheme().is_one_of("http"sv, "https"sv) || !top_url.scheme().is_one_of("http"sv, "https"sv))
        return {};

    if (auto top_site = Web::content_blocking_site(top_url); top_site.has_value()) {
        if (!Application::settings().content_blocker_enabled_for_site(*top_site))
            return {};
    }

    return Epoch::ai_marked_policy_json(
        frame_url.serialize(),
        top_url.serialize(),
        true,
        Application::settings().content_blocker_ai_sites());
}

Optional<Web::WebExtensions::ContentScriptsOfExtension> ai_marked_content_scripts_for_document(URL::URL const& frame_url, URL::URL const& top_url)
{
    auto policy_json = ai_marked_policy_json_for_document(frame_url, top_url);
    if (!policy_json.has_value())
        return {};

    auto source = ai_marked_page_script_source();
    if (!source.has_value())
        return {};

    Vector<Web::WebExtensions::ContentScriptFile> document_start_scripts;
    document_start_scripts.append({
        .url = String::from_utf8_without_validation(AI_MARKED_SCRIPT_URL.bytes()),
        .source = *source,
        .world = Web::WebExtensions::ContentScriptWorld::Isolated,
    });

    return Web::WebExtensions::ContentScriptsOfExtension {
        .extension_uuid = String::from_utf8_without_validation(AI_MARKED_UUID.bytes()),
        .extension_load_serial = 0,
        .api_bootstrap_json = policy_json.release_value(),
        .style_sheets = {},
        .user_style_sheets = {},
        .document_start_scripts = move(document_start_scripts),
        .document_end_scripts = {},
        .document_idle_scripts = {},
    };
}

Optional<Web::WebExtensions::ContentInjection> ai_marked_live_injection_for_document(URL::URL const& frame_url, URL::URL const& top_url)
{
    if (!frame_url.scheme().is_one_of("http"sv, "https"sv) || !top_url.scheme().is_one_of("http"sv, "https"sv))
        return {};

    if (auto policy_json = ai_marked_policy_json_for_document(frame_url, top_url); policy_json.has_value()) {
        auto source = ai_marked_page_script_source();
        if (!source.has_value())
            return {};

        Vector<Web::WebExtensions::ContentScriptFile> files;
        files.append({
            .url = String::from_utf8_without_validation(AI_MARKED_SCRIPT_URL.bytes()),
            .source = *source,
            .world = Web::WebExtensions::ContentScriptWorld::Isolated,
        });
        return Web::WebExtensions::ContentInjection {
            .kind = Web::WebExtensions::ContentInjectionKind::Script,
            .extension_uuid = String::from_utf8_without_validation(AI_MARKED_UUID.bytes()),
            .extension_load_serial = 0,
            .api_bootstrap_json = policy_json.release_value(),
            .files = move(files),
            .run_at = Web::WebExtensions::ContentInjectionTime::DocumentStart,
            .is_user_style_sheet = false,
        };
    }

    Vector<Web::WebExtensions::ContentScriptFile> files;
    files.append({
        .url = String::from_utf8_without_validation(AI_MARKED_SCRIPT_URL.bytes()),
        .source = String::from_utf8_without_validation(AI_MARKED_DISABLE_SOURCE.bytes()),
        .world = Web::WebExtensions::ContentScriptWorld::Isolated,
    });
    return Web::WebExtensions::ContentInjection {
        .kind = Web::WebExtensions::ContentInjectionKind::Script,
        .extension_uuid = String::from_utf8_without_validation(AI_MARKED_UUID.bytes()),
        .extension_load_serial = 0,
        .api_bootstrap_json = "{\"enabled\":false}"_string,
        .files = move(files),
        .run_at = Web::WebExtensions::ContentInjectionTime::DocumentStart,
        .is_user_style_sheet = false,
    };
}

}
