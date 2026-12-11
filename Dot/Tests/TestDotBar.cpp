/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <Dot/Dot.h>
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
    Test::TemporaryDirectory temp_dir { "dot-bar-test"sv };
    Dot::init(temp_dir.path().string());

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

TEST_CASE(bar_bang_and_slash_commands_resolve_even_without_popup_suggestions)
{
    Test::TemporaryDirectory temp_dir { "dot-bar-verbatim"sv };
    Dot::init(temp_dir.path().string());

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
    type_text(field, QStringLiteral("/dot"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), "about:dot-settings"sv);

    for (auto pair : { std::pair { "/reader", "about:reading-list?action=reader" }, std::pair { "/reading save", "about:reading-list?action=save" }, std::pair { "/reading list", "about:reading-list" } }) {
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
    auto reply = Dot::answer("setDotSettings"sv, JsonValue { move(disable_bangs) });
    EXPECT(reply.has_value());

    navigated_url.clear();
    type_text(field, QStringLiteral("!w cats"));
    press_return(field);
    EXPECT(navigated_url.has_value());
    EXPECT_EQ(navigated_url->to_string(), settings.search_engine_settings().engine->format_search_query_for_navigation("!w cats"sv));
}
