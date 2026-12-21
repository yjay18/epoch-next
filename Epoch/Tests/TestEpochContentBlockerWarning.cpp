/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
#include "PageTest.h"
#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <Epoch/Epoch.h>
#include <LibCore/Directory.h>
#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebView/Application.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Profile.h>
#include <LibWebView/Settings.h>

namespace {

struct RouteResponse {
    ByteString content_type;
    ByteBuffer body;
};

class LoopbackServer {
public:
    explicit LoopbackServer(Function<RouteResponse(StringView target)> handler)
        : m_handler(move(handler))
        , m_server(MUST(Core::TCPServer::try_create()))
    {
        MUST(m_server->listen({ 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto socket = MUST(m_server->accept());
            auto* client = socket.ptr();
            client->on_ready_to_read = [this, client, request = ByteBuffer {}]() mutable {
                u8 buffer[8192];
                auto part = client->read_some(buffer);
                if (part.is_error() || part.value().is_empty() || request.size() > 65536) {
                    client->close();
                    return;
                }
                request.append(part.value());
                auto text = StringView { request.bytes() };
                if (!text.contains("\r\n\r\n"sv))
                    return;

                auto words = text.split_view(' ');
                StringView target = words.size() > 1 ? words[1] : "/"sv;
                auto query_pos = target.find('?');
                auto path = query_pos.has_value() ? target.substring_view(0, *query_pos) : target;
                m_hits.ensure(ByteString { path }) += 1;

                auto route = m_handler(target);
                auto headers = ByteString::formatted(
                    "HTTP/1.1 200 OK\r\nContent-Type: {}\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                    route.content_type, route.body.size());
                (void)client->set_blocking(true);
                (void)client->write_until_depleted(headers.bytes());
                (void)client->write_until_depleted(route.body.bytes());
                client->close();
            };
            m_sockets.append(move(socket));
        };
    }

    u16 port() const { return m_server->local_port().value(); }

    String url(StringView target) const
    {
        return MUST(String::formatted("http://127.0.0.1:{}{}", port(), target));
    }

    size_t hits(StringView path) const
    {
        return m_hits.get(ByteString { path }).value_or(0);
    }

private:
    Function<RouteResponse(StringView)> m_handler;
    NonnullRefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_sockets;
    HashMap<ByteString, size_t> m_hits;
};

static RouteResponse text_response(ByteString content_type, ByteString body)
{
    return {
        .content_type = move(content_type),
        .body = MUST(ByteBuffer::copy(body.bytes())),
    };
}

static NonnullOwnPtr<WebView::HeadlessWebView> make_headless_view()
{
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = MUST(Gfx::load_system_theme(theme_path.string()));
    auto view = WebView::HeadlessWebView::create(move(theme), { 1280, 820 });
    view->on_web_content_crashed = [](auto) {
        warnln("Epoch Next test page crashed");
        _Exit(EXIT_FAILURE);
    };
    return view;
}

static void write_list_and_reload(WebView::Settings& settings, StringView list_id, Optional<StringView> rules)
{
    auto lists_dir = LexicalPath::join(WebView::Application::profile().paths().data, "ContentBlocking/Lists"sv);
    TRY_OR_FAIL(Core::Directory::create(lists_dir.string(), Core::Directory::CreateDirectories::Yes));
    auto path = LexicalPath::join(lists_dir.string(), ByteString::formatted("{}.txt", list_id)).string();
    if (rules.has_value()) {
        auto file = TRY_OR_FAIL(Core::File::open(path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted(rules->bytes()));
        file->close();
    } else if (FileSystem::exists(path)) {
        TRY_OR_FAIL(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
    }
    settings.set_content_blocker_list_enabled(list_id, false);
    settings.set_content_blocker_list_enabled(list_id, true);
}

static void load_expecting(WebView::HeadlessWebView& view, StringView target_address, URL::URL const& expected_loaded_url)
{
    auto target_url = URL::Parser::basic_parse(target_address).release_value();
    Optional<URL::URL> actual_url;
    view.on_load_finish = [&](auto const& loaded_url) {
        if (loaded_url.equals(URL::about_blank(), URL::ExcludeFragment::Yes) && !expected_loaded_url.equals(URL::about_blank(), URL::ExcludeFragment::Yes))
            return;
        actual_url = loaded_url;
    };
    view.load_from_browser_ui(target_url);
    Core::EventLoop::current().spin_until([&] { return actual_url.has_value(); });
    view.on_load_finish = {};
    EXPECT_EQ(actual_url->serialize(), expected_loaded_url.serialize());
}

static void click_and_wait_for(WebView::HeadlessWebView& view, StringView button_id, URL::URL const& expected_url)
{
    bool loaded = false;
    view.on_load_finish = [&](auto const& loaded_url) {
        if (loaded_url.equals(expected_url, URL::ExcludeFragment::Yes))
            loaded = true;
    };
    view.run_javascript(MUST(String::formatted("document.getElementById('{}').click();", button_id)));
    Core::EventLoop::current().spin_until([&] {
        return loaded || (view.url().equals(expected_url, URL::ExcludeFragment::Yes) && !view.traversable().has_uncommitted_navigation());
    });
    view.on_load_finish = {};
    EXPECT(view.url().equals(expected_url, URL::ExcludeFragment::Yes));
}

}

TEST_CASE(top_level_content_blocker_warning_and_tab_scoped_bypass)
{
    Test::HeadlessTestEnvironment environment { "TestEpochContentBlockerWarning"sv, 120 };
    for (auto key : { "XDG_DATA_HOME"sv, "XDG_CONFIG_HOME"sv, "XDG_CACHE_HOME"sv, "XDG_STATE_HOME"sv, "XDG_RUNTIME_DIR"sv })
        TRY_OR_FAIL(Core::Environment::set(key, environment.directory(), Core::Environment::Overwrite::Yes));
    auto app = TRY_OR_FAIL(environment.create_application(Array { "--temporary-profile"sv }));

    auto& settings = WebView::Application::settings();
    settings.set_background_networking_enabled(false);
    settings.set_filter_list_updates_enabled(false);
    settings.set_content_blocker_enabled(true);

    LoopbackServer server([](StringView target) -> RouteResponse {
        if (target == "/page"sv || target == "/page2"sv) {
            return text_response("text/html; charset=utf-8", R"HTML(<!doctype html><meta charset="utf-8"><title>Fixture page</title>
<div id="loaded">ok</div>
<script src="/sub.js"></script>
<iframe src="/subframe"></iframe>)HTML");
        }
        if (target == "/allowed"sv)
            return text_response("text/html; charset=utf-8", R"HTML(<!doctype html><meta charset="utf-8"><title>Allowed</title><div id="allowed">ok</div>)HTML");
        if (target == "/parent"sv) {
            return text_response("text/html; charset=utf-8", R"HTML(<!doctype html><meta charset="utf-8"><title>Parent</title>
<div id="parent">ok</div>
<iframe src="/blocked-frame"></iframe>)HTML");
        }
        if (target == "/sub.js"sv)
            return text_response("application/javascript; charset=utf-8", "window.__sub_loaded = true;");
        if (target == "/subframe"sv || target == "/blocked-frame"sv)
            return text_response("text/html; charset=utf-8", R"HTML(<!doctype html><meta charset="utf-8"><div id="frame">frame</div>)HTML");
        return text_response("text/html; charset=utf-8", "<!doctype html><title>Empty</title>");
    });

    auto blocked_url = URL::URL::about("blocked"sv);
    auto page_url = URL::Parser::basic_parse(server.url("/page"sv)).release_value();
    auto page2_url = URL::Parser::basic_parse(server.url("/page2"sv)).release_value();
    auto allowed_url = URL::Parser::basic_parse(server.url("/allowed"sv)).release_value();
    auto parent_url = URL::Parser::basic_parse(server.url("/parent"sv)).release_value();

    // 1. Dangerous list (uBlockBadware) + Go back when there is no prior entry -> new tab page.
    write_list_and_reload(settings, "uBlockBadware"sv, "||127.0.0.1^"sv);
    auto view1 = make_headless_view();
    load_expecting(*view1, server.url("/page"sv), blocked_url);
    EXPECT_EQ(server.hits("/page"sv), 0u);

    Epoch::TestPage::run(*view1, R"JS(
        await until(() => $("host").textContent === "127.0.0.1" && !$("continue").hidden, "uBlockBadware warning populated");
        expect(document.title === "Dangerous site", "dangerous document title");
        expect($("heading").textContent === "Dangerous site", "dangerous heading");
        expect($("list").textContent === "uBlock badware risks", "uBlockBadware list name");
        expect($("back").textContent === "Go back", "primary button copy");
        expect($("continue").textContent === "Continue anyway", "secondary button copy");
    )JS"sv);

    auto new_tab_url = settings.new_tab_page_url();
    click_and_wait_for(*view1, "back"sv, new_tab_url);
    EXPECT_EQ(view1->url().serialize_path(), "newtab"sv);

    // 2. Navigate to about:about, then blocked host, then Go back -> returns to about:about.
    Epoch::TestPage::load(*view1, "about:about"sv);
    load_expecting(*view1, server.url("/page"sv), blocked_url);
    Epoch::TestPage::run(*view1, R"JS(
        await until(() => $("host").textContent === "127.0.0.1" && !$("continue").hidden, "warning populated before back");
    )JS"sv);
    click_and_wait_for(*view1, "back"sv, URL::URL::about("about"sv));

    // 3. Dangerous list (urlhaus).
    write_list_and_reload(settings, "uBlockBadware"sv, {});
    write_list_and_reload(settings, "urlhaus"sv, "||127.0.0.1^"sv);
    load_expecting(*view1, server.url("/page"sv), blocked_url);
    Epoch::TestPage::run(*view1, R"JS(
        await until(() => $("list").textContent === "URLhaus" && !$("continue").hidden, "URLhaus warning populated");
        expect(document.title === "Dangerous site", "URLhaus document title");
        expect($("heading").textContent === "Dangerous site", "URLhaus heading");
        expect($("host").textContent === "127.0.0.1", "URLhaus host");
    )JS"sv);

    // 4. Non-dangerous list (easyList) -> "Blocked site", Continue anyway bypasses only this host in this tab,
    //    leaves subresources and subframes silently blocked, and persists nothing.
    write_list_and_reload(settings, "urlhaus"sv, {});
    write_list_and_reload(settings, "easyList"sv, "||127.0.0.1^"sv);
    load_expecting(*view1, server.url("/page"sv), blocked_url);
    Epoch::TestPage::run(*view1, R"JS(
        await until(() => $("list").textContent === "EasyList" && !$("continue").hidden, "EasyList warning populated");
        expect(document.title === "Blocked site", "non-dangerous document title");
        expect($("heading").textContent === "Blocked site", "non-dangerous heading");
        expect($("host").textContent === "127.0.0.1", "non-dangerous host");
    )JS"sv);

    click_and_wait_for(*view1, "continue"sv, page_url);
    Epoch::TestPage::run(*view1, R"JS(
        expect($("loaded").textContent === "ok", "bypassed document loaded");
        await sleep(200);
        expect(window.__sub_loaded !== true, "blocked script stays blocked");
    )JS"sv);
    EXPECT_EQ(server.hits("/page"sv), 1u);
    EXPECT_EQ(server.hits("/sub.js"sv), 0u);
    EXPECT_EQ(server.hits("/subframe"sv), 0u);

    load_expecting(*view1, server.url("/page2"sv), page2_url);
    Epoch::TestPage::run(*view1, R"JS(
        expect($("loaded").textContent === "ok", "session bypass covers later navigations in same tab");
    )JS"sv);
    EXPECT_EQ(server.hits("/page2"sv), 1u);
    EXPECT_EQ(server.hits("/sub.js"sv), 0u);
    EXPECT_EQ(server.hits("/subframe"sv), 0u);

    auto view2 = make_headless_view();
    load_expecting(*view2, server.url("/page"sv), blocked_url);
    Epoch::TestPage::run(*view2, R"JS(
        await until(() => $("list").textContent === "EasyList" && !$("continue").hidden, "second tab still shows warning");
        expect($("heading").textContent === "Blocked site", "second tab heading");
        expect($("host").textContent === "127.0.0.1", "second tab host");
    )JS"sv);
    EXPECT_EQ(server.hits("/page"sv), 1u);

    EXPECT(settings.content_blocker_disabled_sites().is_empty());
    auto settings_path = LexicalPath::join(WebView::Application::profile().paths().config, "Settings.json"sv).string();
    if (FileSystem::exists(settings_path)) {
        auto file = TRY_OR_FAIL(Core::File::open(settings_path, Core::File::OpenMode::Read));
        auto contents = TRY_OR_FAIL(file->read_until_eof());
        EXPECT(!StringView { contents.bytes() }.contains("127.0.0.1"sv));
    }

    // 5. Exception rule (@@) wins over blocking rule.
    settings.set_custom_content_blocker_filters("@@/allowed$document"_string);
    load_expecting(*view2, server.url("/allowed"sv), allowed_url);
    Epoch::TestPage::run(*view2, R"JS(
        expect($("allowed").textContent === "ok", "exception rule allows document");
    )JS"sv);
    EXPECT_EQ(server.hits("/allowed"sv), 1u);
    settings.set_custom_content_blocker_filters({});

    // 6. Per-site blocking exception wins over blocking rule.
    TRY_OR_FAIL(settings.set_content_blocker_enabled_for_site("127.0.0.1"sv, false));
    load_expecting(*view2, server.url("/page"sv), page_url);
    Epoch::TestPage::run(*view2, R"JS(
        expect($("loaded").textContent === "ok", "per-site exception loads document");
    )JS"sv);
    TRY_OR_FAIL(settings.set_content_blocker_enabled_for_site("127.0.0.1"sv, true));

    // 7. Blocked subframe on a non-blocked top-level page stays silently blocked.
    write_list_and_reload(settings, "easyList"sv, {});
    write_list_and_reload(settings, "uBlockBadware"sv, "/blocked-frame$all"sv);
    load_expecting(*view2, server.url("/parent"sv), parent_url);
    Epoch::TestPage::run(*view2, R"JS(
        expect($("parent").textContent === "ok", "top-level page loads");
        await sleep(200);
    )JS"sv);
    EXPECT_EQ(server.hits("/parent"sv), 1u);
    EXPECT_EQ(server.hits("/blocked-frame"sv), 0u);
}
