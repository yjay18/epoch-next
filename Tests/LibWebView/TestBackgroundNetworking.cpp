/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/AiMarked.h>
#include <LibWebView/ContentBlockerIncludes.h>
#include <LibWebView/Settings.h>

static ByteString settings_path()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-background-networking-{}.json", Core::System::getpid())).string();
}

static void remove_settings_file()
{
    if (FileSystem::exists(settings_path()))
        MUST(FileSystem::remove(settings_path(), FileSystem::RecursionMode::Disallowed));
}

static void write_settings_file(StringView contents)
{
    auto file = MUST(Core::File::open(settings_path(), Core::File::OpenMode::Write));
    MUST(file->write_until_depleted(contents.bytes()));
}

static bool is_default_enabled_list(StringView identifier)
{
    return identifier.is_one_of(
        "easyList"sv,
        "easyPrivacy"sv,
        "uBlockFilters"sv,
        "uBlockPrivacy"sv,
        "uBlockUnbreak"sv,
        "uBlockQuickFixes"sv,
        "uBlockBadware"sv,
        "peterLowe"sv,
        "urlhaus"sv);
}

TEST_CASE(content_blocker_list_registry)
{
    remove_settings_file();
    auto settings = WebView::Settings::create(settings_path());
    auto const& definitions = settings.content_blocker_lists();
    EXPECT_EQ(definitions.size(), 34u);

    size_t default_enabled_count = 0;
    for (size_t i = 0; i < definitions.size(); ++i) {
        auto const& definition = definitions[i];
        bool expected_enabled = is_default_enabled_list(definition.identifier);
        EXPECT_EQ(definition.enabled, expected_enabled);
        if (expected_enabled)
            ++default_enabled_count;
        EXPECT(!definition.identifier.is_empty());
        EXPECT(!definition.name.is_empty());
        EXPECT(!definition.description.is_empty());
        auto const& url = definition.url;
        EXPECT(url.has_value());
        EXPECT(url->scheme() == "https"sv);

        for (size_t j = i + 1; j < definitions.size(); ++j)
            EXPECT(definition.identifier != definitions[j].identifier);
    }
    EXPECT_EQ(default_enabled_count, 9u);
}

TEST_CASE(feature_policy)
{
    remove_settings_file();
    auto settings = WebView::Settings::create(settings_path());

    EXPECT(!settings.automatic_filter_list_updates_allowed());

    settings.set_filter_list_updates_enabled(true);
    EXPECT(settings.automatic_filter_list_updates_allowed());

    settings.set_background_networking_enabled(false);
    EXPECT(!settings.automatic_filter_list_updates_allowed());
    EXPECT(settings.filter_list_updates_enabled());

    settings.set_background_networking_enabled(true);
    EXPECT(settings.automatic_filter_list_updates_allowed());

    settings.set_filter_list_updates_enabled(false);
    EXPECT(!settings.automatic_filter_list_updates_allowed());
    remove_settings_file();
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)
TEST_CASE(update_check_policy)
{
    remove_settings_file();
    auto settings = WebView::Settings::create(settings_path());

    EXPECT(settings.update_checks_enabled());
    EXPECT(settings.automatic_update_checks_allowed());

    settings.set_background_networking_enabled(false);
    EXPECT(!settings.automatic_update_checks_allowed());
    EXPECT(settings.update_checks_enabled());

    settings.set_background_networking_enabled(true);
    settings.set_update_checks_enabled(false);
    EXPECT(!settings.automatic_update_checks_allowed());

    auto reloaded = WebView::Settings::create(settings_path());
    EXPECT(!reloaded.update_checks_enabled());
    EXPECT(reloaded.automatic_update_checks_allowed() == false);
    EXPECT_EQ(reloaded.config_variable_as_integer<u32>(WebView::ConfigVariableID::UpdateCheckInterval), 240u);

    reloaded.set_config_variable(WebView::ConfigVariableID::UpdateCheckInterval, JsonValue { 4 });
    EXPECT_EQ(reloaded.config_variable_as_integer<u32>(WebView::ConfigVariableID::UpdateCheckInterval), 240u);
    reloaded.set_config_variable(WebView::ConfigVariableID::UpdateCheckInterval, JsonValue { 5 });
    EXPECT_EQ(reloaded.config_variable_as_integer<u32>(WebView::ConfigVariableID::UpdateCheckInterval), 5u);
    remove_settings_file();
}
#endif

TEST_CASE(settings_are_persistent)
{
    remove_settings_file();

    {
        auto settings = WebView::Settings::create(settings_path());
        settings.set_filter_list_updates_enabled(false);
        settings.set_background_networking_enabled(false);
    }

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.filter_list_updates_enabled());
    EXPECT(!settings.background_networking_enabled());
    remove_settings_file();
}

TEST_CASE(content_blocker_list_settings_are_persistent)
{
    remove_settings_file();

    String subscription_identifier;
    String local_identifier;
    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT(settings.content_blocker_list("easyList"sv)->enabled);
        EXPECT(settings.content_blocker_list("uBlockFilters"sv)->enabled);
        EXPECT(!settings.content_blocker_list("easyListCookie"sv)->enabled);

        settings.set_content_blocker_list_enabled("easyList"sv, false);
        settings.set_content_blocker_list_enabled("uBlockFilters"sv, false);
        settings.set_content_blocker_list_enabled("easyListCookie"sv, true);
        subscription_identifier = settings.add_content_blocker_list("https://example.com/filters.txt"_string, URL::Parser::basic_parse("https://example.com/filters.txt"sv));
        settings.set_content_blocker_list_enabled(subscription_identifier, false);
        local_identifier = settings.add_content_blocker_list("my-filters.txt"_string);
        settings.set_content_blocker_list_enabled(local_identifier, false);
        settings.set_custom_content_blocker_filters("example.com##.advertisement"_string);
    }

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.content_blocker_list("easyList"sv)->enabled);
    EXPECT(!settings.content_blocker_list("uBlockFilters"sv)->enabled);
    EXPECT(settings.content_blocker_list("easyListCookie"sv)->enabled);
    EXPECT(settings.content_blocker_list("easyPrivacy"sv)->enabled);
    EXPECT_EQ(settings.content_blocker_lists().size(), 34u + 2);
    auto const& subscription = settings.content_blocker_list(subscription_identifier).value();
    EXPECT_EQ(subscription.url->serialize(), "https://example.com/filters.txt"sv);
    EXPECT(!subscription.enabled);
    auto const& local = settings.content_blocker_list(local_identifier).value();
    EXPECT_EQ(local.name, "my-filters.txt"sv);
    EXPECT(!local.url.has_value());
    EXPECT(!local.enabled);
    EXPECT_EQ(settings.custom_content_blocker_filters(), "example.com##.advertisement"sv);

    EXPECT(!settings.remove_content_blocker_list("easyList"sv));
    EXPECT(!settings.remove_content_blocker_list("unknown"sv));
    EXPECT(settings.remove_content_blocker_list(subscription_identifier));
    EXPECT(settings.remove_content_blocker_list(local_identifier));
    EXPECT_EQ(settings.content_blocker_lists().size(), 34u);

    remove_settings_file();
}

TEST_CASE(content_blocker_list_settings_reject_built_in_identifiers)
{
    remove_settings_file();
    write_settings_file(R"({
        "contentBlockers": {
            "customSubscriptions": [
                { "identifier": "easyList", "url": "https://example.com/reserved.txt", "enabled": true },
                { "identifier": "custom-list", "url": "https://example.com/custom.txt", "enabled": true }
            ],
            "localLists": [
                { "identifier": "easyPrivacy", "name": "reserved.txt", "enabled": true },
                { "identifier": "local-list", "name": "local.txt", "enabled": true }
            ]
        }
    })"sv);

    auto settings = WebView::Settings::create(settings_path());
    EXPECT_EQ(settings.content_blocker_lists().size(), 34u + 2);
    EXPECT(settings.content_blocker_list("custom-list"sv).has_value());
    EXPECT(settings.content_blocker_list("local-list"sv).has_value());
    EXPECT(settings.content_blocker_list("easyList"sv)->built_in);
    EXPECT(settings.content_blocker_list("easyPrivacy"sv)->built_in);
    remove_settings_file();
}

TEST_CASE(existing_settings_merge_new_ublock_defaults)
{
    remove_settings_file();
    write_settings_file(R"({
        "contentBlockers": {
            "enabled": true,
            "builtInLists": {
                "easyList": false,
                "easyPrivacy": true,
                "easyListCookie": true
            }
        }
    })"sv);

    auto settings = WebView::Settings::create(settings_path());
    EXPECT(!settings.content_blocker_list("easyList"sv)->enabled);
    EXPECT(settings.content_blocker_list("easyPrivacy"sv)->enabled);
    EXPECT(settings.content_blocker_list("easyListCookie"sv)->enabled);
    for (auto id : { "uBlockFilters"sv, "uBlockPrivacy"sv, "uBlockUnbreak"sv, "uBlockQuickFixes"sv, "uBlockBadware"sv, "peterLowe"sv, "urlhaus"sv })
        EXPECT(settings.content_blocker_list(id)->enabled);

    remove_settings_file();
}

TEST_CASE(content_blocker_include_parsing_and_expansion)
{
    // Valid directive forms and rejected invalid forms.
    EXPECT_EQ(WebView::parse_content_blocker_include_line("!#include filters-2026.txt"sv), "filters-2026.txt"sv);
    EXPECT_EQ(WebView::parse_content_blocker_include_line("!#include sub_1.txt  \t\r"sv), "sub_1.txt"sv);
    EXPECT(!WebView::parse_content_blocker_include_line("!#include ../a.txt"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include sub/a.txt"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include a..b.txt"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include https://evil.com/a.txt"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include .hidden.txt"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include a.css"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include a.txt?q=1"sv).has_value());
    EXPECT(!WebView::parse_content_blocker_include_line("!#include  a.txt"sv).has_value());

    // Extraction deduplicates and enforces max 20 includes and NUL rejection.
    auto extracted = MUST(WebView::extract_content_blocker_includes("!#include a.txt\n!#include b.txt\n!#include a.txt\n"sv.bytes()));
    EXPECT_EQ(extracted.size(), 2u);
    EXPECT_EQ(extracted[0], "a.txt"sv);
    EXPECT_EQ(extracted[1], "b.txt"sv);

    StringBuilder too_many;
    for (size_t i = 0; i <= WebView::maximum_content_blocker_includes; ++i)
        too_many.appendff("!#include list-{}.txt\n", i);
    EXPECT(WebView::extract_content_blocker_includes(too_many.string_view().bytes()).is_error());
    EXPECT(WebView::extract_content_blocker_includes("!#include a.txt\0"sv.bytes()).is_error());

    // Same-folder HTTPS and loopback HTTP resolution & redirect validation.
    auto https_base = URL::Parser::basic_parse("https://ublockorigin.github.io/uAssets/filters/filters.txt"sv).value();
    auto resolved = WebView::resolve_content_blocker_include_url(https_base, "filters-2026.txt"sv);
    EXPECT(resolved.has_value());
    EXPECT_EQ(resolved->serialize(), "https://ublockorigin.github.io/uAssets/filters/filters-2026.txt"sv);

    auto http_public = URL::Parser::basic_parse("http://example.com/filters/filters.txt"sv).value();
    EXPECT(!WebView::resolve_content_blocker_include_url(http_public, "sub.txt"sv).has_value());

    auto http_loopback = URL::Parser::basic_parse("http://127.0.0.1:8080/filters/filters.txt"sv).value();
    auto resolved_loopback = WebView::resolve_content_blocker_include_url(http_loopback, "sub.txt"sv);
    EXPECT(resolved_loopback.has_value());
    EXPECT_EQ(resolved_loopback->serialize(), "http://127.0.0.1:8080/filters/sub.txt"sv);

    EXPECT(WebView::content_blocker_include_redirect_allowed(https_base, URL::Parser::basic_parse("https://ublockorigin.github.io/other/sub.txt"sv).value()));
    EXPECT(!WebView::content_blocker_include_redirect_allowed(https_base, URL::Parser::basic_parse("https://evil.example/sub.txt"sv).value()));
    EXPECT(!WebView::content_blocker_include_redirect_allowed(https_base, URL::Parser::basic_parse("http://ublockorigin.github.io/uAssets/filters/sub.txt"sv).value()));

    // Clean expansion preserving line boundaries and rejecting NUL / oversize.
    HashMap<String, ByteBuffer> includes;
    includes.set("a.txt"_string, MUST(ByteBuffer::copy("||one.example^"sv.bytes())));
    includes.set("b.txt"_string, MUST(ByteBuffer::copy("||two.example^\n"sv.bytes())));
    auto expanded = MUST(WebView::expand_content_blocker_includes("!head\n!#include a.txt\n||mid.example^\n!#include b.txt\n!tail"sv.bytes(), includes));
    EXPECT_EQ(StringView { expanded.bytes() }, "!head\n||one.example^\n||mid.example^\n||two.example^\n!tail"sv);

    HashMap<String, ByteBuffer> huge_includes;
    auto huge = MUST(ByteBuffer::create_uninitialized(WebView::maximum_expanded_content_blocker_list_size));
    huge.bytes().fill('a');
    huge_includes.set("big.txt"_string, move(huge));
    EXPECT(WebView::expand_content_blocker_includes("!head\n!#include big.txt\n"sv.bytes(), huge_includes).is_error());
}

TEST_CASE(content_blocker_ai_marked_settings_and_site_extraction)
{
    remove_settings_file();
    {
        auto settings = WebView::Settings::create(settings_path());
        EXPECT(!settings.content_blocker_hide_ai_marked_content());
        EXPECT(settings.content_blocker_ai_sites().is_empty());

        settings.set_content_blocker_hide_ai_marked_content(true);
        EXPECT(settings.content_blocker_hide_ai_marked_content());

        EXPECT(settings.add_content_blocker_ai_site("  .Sub.Civitai.COM  "sv));
        EXPECT(!settings.add_content_blocker_ai_site("sub.civitai.com"sv));
        EXPECT(settings.add_content_blocker_ai_site("civitai.com"sv));
        EXPECT(settings.add_content_blocker_ai_site("example.ai/images"sv));
        EXPECT(!settings.add_content_blocker_ai_site("!comment"sv));
        EXPECT(!settings.add_content_blocker_ai_site("   "sv));
        EXPECT(!settings.add_content_blocker_ai_site("bad site.com"sv));

        EXPECT_EQ(settings.content_blocker_ai_sites().size(), 3u);
        EXPECT_EQ(settings.content_blocker_ai_sites()[0], "sub.civitai.com"sv);
        EXPECT_EQ(settings.content_blocker_ai_sites()[1], "civitai.com"sv);
        EXPECT_EQ(settings.content_blocker_ai_sites()[2], "example.ai/images"sv);
    }

    // Round-trip persistence.
    {
        auto reloaded = WebView::Settings::create(settings_path());
        EXPECT(reloaded.content_blocker_hide_ai_marked_content());
        EXPECT_EQ(reloaded.content_blocker_ai_sites().size(), 3u);
        EXPECT(reloaded.remove_content_blocker_ai_site(".Sub.Civitai.COM"sv));
        EXPECT(!reloaded.remove_content_blocker_ai_site("nonexistent.example"sv));
    }

    // Reload after removal.
    {
        auto reloaded = WebView::Settings::create(settings_path());
        EXPECT_EQ(reloaded.content_blocker_ai_sites().size(), 2u);
        EXPECT_EQ(reloaded.content_blocker_ai_sites()[0], "civitai.com"sv);
        EXPECT_EQ(reloaded.content_blocker_ai_sites()[1], "example.ai/images"sv);
    }

    // Normalization when loading legacy / hand-edited JSON.
    remove_settings_file();
    write_settings_file(R"({
        "contentBlockers": {
            "hideAiMarkedContent": true,
            "aiSites": [
                ".Lexica.ART",
                "lexica.art",
                "!comment",
                "",
                "bad host",
                "  OPENART.ai  "
            ]
        }
    })"sv);
    {
        auto parsed = WebView::Settings::create(settings_path());
        EXPECT(parsed.content_blocker_hide_ai_marked_content());
        EXPECT_EQ(parsed.content_blocker_ai_sites().size(), 2u);
        EXPECT_EQ(parsed.content_blocker_ai_sites()[0], "lexica.art"sv);
        EXPECT_EQ(parsed.content_blocker_ai_sites()[1], "openart.ai"sv);
    }
    remove_settings_file();

    // Link redirect unwrapping + registrable domain extraction.
    auto check_site = [](StringView raw_url) -> Optional<String> {
        auto url = URL::Parser::basic_parse(raw_url);
        VERIFY(url.has_value());
        return WebView::ai_marked_site_for_link(*url);
    };

    EXPECT_EQ(check_site("https://www.google.com/url?q=https%3A%2F%2Fsub.civitai.com%2Fmodels&sa=U"sv), "civitai.com"sv);
    EXPECT_EQ(check_site("https://www.google.com/imgres?imgurl=https://cdn.example/a.jpg&imgrefurl=https%3A%2F%2Flexica.art%2Fprompt"sv), "lexica.art"sv);

    auto bing_b64 = MUST(AK::encode_base64url("https://www.midjourney.com/showcase"sv.bytes(), AK::OmitPadding::Yes));
    auto bing_url = MUST(String::formatted("https://www.bing.com/ck/a?!&&u=a1{}&ntb=1", bing_b64));
    EXPECT_EQ(check_site(bing_url), "midjourney.com"sv);

    EXPECT_EQ(check_site("https://www.bing.com/images/search?view=detailV2&mediaurl=https%3A%2F%2Fa.b.co.uk%2Fimg.png"sv), "b.co.uk"sv);
    EXPECT_EQ(check_site("https://duckduckgo.com/l/?uddg=https%3A%2F%2Fopenart.ai%2Fhome"sv), "openart.ai"sv);
    EXPECT_EQ(check_site("http://127.0.0.1:8080/page"sv), "127.0.0.1"sv);
    EXPECT_EQ(check_site("http://localhost:3000/page"sv), "localhost"sv);
    EXPECT(!check_site("mailto:user@example.com"sv).has_value());
    EXPECT(!check_site("javascript:alert(1)"sv).has_value());
    EXPECT(!check_site("about:settings"sv).has_value());
}
