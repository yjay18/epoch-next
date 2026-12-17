/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <Epoch/CommandSuggestions.h>
#include <Epoch/Epoch.h>
#include <LibTest/TemporaryDirectory.h>
#include <LibTest/TestCase.h>
#include <LibWebView/Autocomplete.h>
#include <LibWebView/SearchEngine.h>
#include <LibWebView/URL.h>
#include <UI/Qt/LocationEdit.h>

#include <QCoreApplication>
#include <QKeyEvent>
#include <QWidget>

namespace {

class EmptySuggestionProvider final : public WebView::OmniboxSuggestionProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    virtual void query(WebView::AutocompleteQueryID query_id, String, size_t) override
    {
        on_suggestions(query_id, {}, WebView::AutocompleteResultKind::Final);
    }

    virtual void cancel() override { }
};

class VerbatimSuggestionProvider final : public WebView::OmniboxSuggestionProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit VerbatimSuggestionProvider(WebView::Settings& settings)
        : m_settings(settings)
    {
    }

    virtual void query(WebView::AutocompleteQueryID query_id, String query, size_t) override
    {
        Vector<WebView::AutocompleteSuggestion> rows;
        if (auto local = Epoch::command_suggestions(query, 8, WebView::IsPrivate::No); local.has_value()) {
            last_rows = local.value();
            on_suggestions(query_id, local.release_value(), WebView::AutocompleteResultKind::Final);
            return;
        }
        auto trimmed = query.bytes_as_string_view().trim_whitespace();
        if (auto verbatim = WebView::make_verbatim_autocomplete_suggestion(trimmed, WebView::classify_user_input(trimmed), m_settings.search_engine_settings().engine); verbatim.has_value())
            rows.append(verbatim.release_value());
        last_rows = rows;
        on_suggestions(query_id, move(rows), WebView::AutocompleteResultKind::Final);
    }

    virtual void cancel() override { }

    Vector<WebView::AutocompleteSuggestion> last_rows;

private:
    WebView::Settings& m_settings;
};

void type_text(Ladybird::LocationEdit& field, QString const& text)
{
    field.setFocus();
    QCoreApplication::processEvents();
    field.clear();
    for (QChar ch : text) {
        QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch));
        QCoreApplication::sendEvent(&field, &press);
    }
    QCoreApplication::processEvents();
}

void press_return(Ladybird::LocationEdit& field)
{
    QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(&field, &press);
    QCoreApplication::processEvents();
}

WebView::Settings make_settings_with_search_engine()
{
    auto settings = WebView::Settings::create_from_json(JsonObject {});
    settings.set_search_engine_settings({
        .engine = WebView::SearchEngine {
            .name = "TestSearch"_string,
            .query_url = "https://search.example/?q=%s"_string,
        },
        .suggestions = false,
    });
    return settings;
}

}

TEST_CASE(bar_bang_navigates_to_wikipedia_and_names_destination_in_first_row)
{
    Test::TemporaryDirectory temp_dir { "epoch-bar-test"sv };
    Epoch::init(temp_dir.path().string());

    auto settings = make_settings_with_search_engine();
    auto provider = make<VerbatimSuggestionProvider>(settings);
    auto* provider_ptr = provider.ptr();

    QWidget window;
    Ladybird::LocationEdit field(&window, settings, move(provider));
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();

    Optional<URL::URL> navigated_url;
    field.on_navigation = [&](String, Optional<URL::URL> url, WebView::OmniboxDestinationKind) {
        navigated_url = move(url);
    };

    type_text(field, QStringLiteral("!w cats"));
    EXPECT(!provider_ptr->last_rows.is_empty());
    EXPECT(provider_ptr->last_rows.first().title.has_value());
    EXPECT_EQ(provider_ptr->last_rows.first().title.value(), "Search Wikipedia for cats"sv);

    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "https://en.wikipedia.org/w/index.php?search=cats"sv);
}

TEST_CASE(command_rows_commit_with_no_search_or_adaptive_history_for_a_draft)
{
    Test::TemporaryDirectory temp_dir { "epoch-bar-picker"sv };
    Epoch::init(temp_dir.path().string());
    auto settings = make_settings_with_search_engine();
    auto provider = make<VerbatimSuggestionProvider>(settings);
    auto* provider_ptr = provider.ptr();
    QWidget window;
    Ladybird::LocationEdit field(&window, settings, move(provider));
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();
    String committed;
    Optional<URL::URL> destination;
    field.on_navigation = [&](String input, Optional<URL::URL> url, WebView::OmniboxDestinationKind) {
        committed = move(input);
        destination = move(url);
    };
    type_text(field, QStringLiteral("/rea"));
    VERIFY(provider_ptr->last_rows.size() >= 3);
    EXPECT_EQ(WebView::autocomplete_suggestion_display_text(provider_ptr->last_rows.first()), "/reader"sv);
    press_return(field);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:reading-list?action=reader"sv);

    type_text(field, QStringLiteral("/viz"));
    press_return(field);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:visualizer"sv);

    type_text(field, QStringLiteral("/volume 30%"));
    VERIFY(provider_ptr->last_rows.size() == 1);
    press_return(field);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:epoch?action=volume.30"sv);

    type_text(field, QStringLiteral("/do Which tidal charts apply?"));
    VERIFY(provider_ptr->last_rows.size() == 1);
    EXPECT_EQ(WebView::autocomplete_suggestion_display_text(provider_ptr->last_rows.first()), "/do"sv);
    press_return(field);
    EXPECT_EQ(committed, "/do Which tidal charts apply?"sv);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:research"sv);
    EXPECT(Epoch::command_engagement({ .input = committed, .destination = destination->serialize() }));
    type_text(field, QStringLiteral("/do ghost https://shore.test/guide low tide"));
    VERIFY(provider_ptr->last_rows.size() == 1);
    EXPECT_EQ(WebView::autocomplete_suggestion_display_text(provider_ptr->last_rows.first()), "/ghosts"sv);
    press_return(field);
    EXPECT_EQ(committed, "/do ghost https://shore.test/guide low tide"sv);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:epoch?action=ghosts"sv);
    EXPECT(Epoch::command_engagement({ .input = committed, .destination = destination->serialize() }));
    type_text(field, QStringLiteral("/recall Where did I read about kelp?"));
    VERIFY(provider_ptr->last_rows.size() == 1);
    EXPECT_EQ(WebView::autocomplete_suggestion_display_text(provider_ptr->last_rows.first()), "/recall"sv);
    press_return(field);
    EXPECT_EQ(committed, "/recall Where did I read about kelp?"sv);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:epoch?action=recall"sv);
    EXPECT(Epoch::command_engagement({ .input = committed, .destination = destination->serialize() }));
    type_text(field, QStringLiteral("/ask should stay local"));
    EXPECT(provider_ptr->last_rows.is_empty());
    press_return(field);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:chat?action=ask"sv);
    (void)Epoch::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    type_text(field, QStringLiteral("/ask How does this work?"));
    VERIFY(provider_ptr->last_rows.size() == 1);
    EXPECT_EQ(WebView::autocomplete_suggestion_display_text(provider_ptr->last_rows.first()), "/ask"sv);
    press_return(field);
    EXPECT_EQ(committed, "/ask How does this work?"sv);
    VERIFY(destination.has_value());
    EXPECT_EQ(destination->serialize(), "about:chat?action=ask"sv);
    EXPECT(Epoch::command_engagement({ .input = committed, .destination = destination->serialize() }));
    EXPECT(Epoch::command_engagement({ .input = String {}, .destination = committed }));
    EXPECT(!Epoch::command_engagement({ .input = "web search"_string, .destination = "https://example.test"_string }));
    auto private_rows = Epoch::command_suggestions(committed, 8, WebView::IsPrivate::Yes);
    EXPECT(private_rows.has_value() && private_rows->is_empty());
}

TEST_CASE(bar_bang_and_slash_commands_resolve_even_without_popup_suggestions)
{
    Test::TemporaryDirectory temp_dir { "epoch-bar-verbatim"sv };
    Epoch::init(temp_dir.path().string());

    auto settings = make_settings_with_search_engine();
    QWidget window;
    Ladybird::LocationEdit field(&window, settings, make<EmptySuggestionProvider>());
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();

    Optional<URL::URL> navigated_url;
    field.on_navigation = [&](String, Optional<URL::URL> url, WebView::OmniboxDestinationKind) {
        navigated_url = move(url);
    };

    // Entering "!w cats" with a default search engine configured resolves to Wikipedia, not the search engine.
    type_text(field, QStringLiteral("!w cats"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "https://en.wikipedia.org/w/index.php?search=cats"sv);

    // Bundled bang resolves too.
    navigated_url.clear();
    type_text(field, QStringLiteral("dune !imdb"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "https://www.imdb.com/find?s=all&q=dune"sv);

    // Slash commands open built-in pages.
    navigated_url.clear();
    type_text(field, QStringLiteral("/settings"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "about:settings"sv);

    navigated_url.clear();
    type_text(field, QStringLiteral("/epoch"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "about:epoch-settings"sv);

    for (auto pair : { std::pair { "/reader", "about:reading-list?action=reader" }, std::pair { "/reading save", "about:reading-list?action=save" }, std::pair { "/reading list", "about:reading-list" },
             std::pair { "/tools", "about:epoch?action=tools" }, std::pair { "/shortcuts", "about:epoch?action=tools" }, std::pair { "/new", "about:epoch?action=new" },
             std::pair { "/find", "about:epoch?action=find" }, std::pair { "/incognito", "about:epoch?action=private" }, std::pair { "/zoom reset", "about:epoch?action=zoom-reset" } }) {
        navigated_url.clear();
        type_text(field, QString::fromUtf8(pair.first));
        press_return(field);
        EXPECT(navigated_url.has_value());
        EXPECT_EQ(navigated_url->to_string(), StringView(pair.second, strlen(pair.second)));
    }

    // Plain searches still go to Ladybird's configured search engine.
    navigated_url.clear();
    type_text(field, QStringLiteral("plain search query"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), settings.search_engine_settings().engine->format_search_query_for_navigation("plain search query"sv));

    // Switching bangs off lets "!w cats" fall through to the search engine.
    JsonObject disable_bangs;
    disable_bangs.set("bangs"sv, false);
    auto reply = Epoch::answer("setEpochSettings"sv, JsonValue { move(disable_bangs) });
    EXPECT(reply.has_value());

    navigated_url.clear();
    type_text(field, QStringLiteral("!w cats"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), settings.search_engine_settings().engine->format_search_query_for_navigation("!w cats"sv));
}

TEST_CASE(ask_mode_keeps_prose_local_and_recognizes_addresses_and_commands)
{
    Test::TemporaryDirectory temp_dir { "epoch-bar-ask"sv };
    Epoch::init(temp_dir.path().string());
    using Ladybird::AskBar;
    for (auto text : { "Question: give me a hint"sv, "explain:why"sv, "what about 1.5 mm?"sv, "what is .com?"sv, "my question"sv, "w cats"sv, "you@example.com"sv, "https://example.com/ should I visit?"sv, "🚲"sv }) {
        EXPECT(AskBar::is_question(text));
        auto rows = AskBar::suggestions(MUST(String::from_utf8(text)), 7);
        VERIFY(rows.size() == 1);
        EXPECT(rows[0].is_verbatim);
        EXPECT_EQ(rows[0].text, text);
        EXPECT_EQ(rows[0].title.value(), "Review question in Chat"sv);
    }
    for (auto text : { "/chat"sv, "/ask this question"sv, "/reading save"sv, "/do"sv, "news.example"sv, "about:chat"sv, "http://127.0.0.1:1234"sv, "localhost:8080"sv, "https://example.com?q=star"sv }) {
        EXPECT(!AskBar::is_question(text));
        EXPECT(AskBar::suggestions(MUST(String::from_utf8(text)), 7).is_empty());
    }
    EXPECT(AskBar::suggestions(" "_string, 5).is_empty());
    EXPECT(AskBar::suggestions("stars"_string, 0).is_empty());
}

TEST_CASE(no_ai_search_url_rewrites_while_chat_is_off)
{
    Test::TemporaryDirectory temp_dir { "epoch-no-ai-search"sv };
    Epoch::init(temp_dir.path().string());

    EXPECT_EQ(Epoch::no_ai_search_url("https://www.google.com/search?q=cats"sv), "https://www.google.com/search?q=cats&udm=14"_string);

    JsonObject enable_chat;
    enable_chat.set("enabled"sv, true);
    auto reply = Epoch::answer("chat:enable"sv, JsonValue { move(enable_chat) });
    EXPECT(reply.has_value() && reply->is_object() && reply->as_object().get_bool("enabled"sv) == true);
    EXPECT(!Epoch::no_ai_search_url("https://www.google.com/search?q=cats"sv).has_value());

    JsonObject disable_chat;
    disable_chat.set("enabled"sv, false);
    auto disable_reply = Epoch::answer("chat:enable"sv, JsonValue { move(disable_chat) });
    EXPECT(disable_reply.has_value() && disable_reply->is_object() && disable_reply->as_object().get_bool("enabled"sv) == false);
    EXPECT_EQ(Epoch::no_ai_search_url("https://www.google.com/search?q=cats"sv), "https://www.google.com/search?q=cats&udm=14"_string);
}
