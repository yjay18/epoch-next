/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Dot/BrowserTools.h>
#include <Dot/Dot.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibMain/Main.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QApplication>
#include <QBoxLayout>
#include <QPointer>
#include <QTemporaryDir>
#include <unistd.h>

TEST_CASE(offscreen_qt_tab_captures_the_page_via_the_hub_and_opens_chat_beside_it)
{
    alarm(45);
    QTemporaryDir scratch;
    VERIFY(scratch.isValid());
    for (auto key : { "XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_RUNTIME_DIR" })
        qputenv(key, scratch.path().toUtf8());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    WebView::set_helper_process_directory_for_testing(ByteString { LADYBIRD_BINARY_PATH });
    char name[] = "TestDotWindow";
    char profile[] = "--temporary-profile";
    char* argv[] = { name, profile, nullptr };
    StringView strings[] = { "TestDotWindow"sv, "--temporary-profile"sv };
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    dbgln("Initializing the offscreen Qt application");
    auto app = TRY_OR_FAIL(Ladybird::Application::create({ .argc = 2, .argv = argv, .strings = strings }));
    VERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    VERIFY(app->profile_is_temporary());
    VERIFY(!app->exit_status_if_done().has_value());

    Vector<NonnullOwnPtr<Core::TCPSocket>> sockets;
    auto server = TRY_OR_FAIL(Core::TCPServer::try_create());
    TRY_OR_FAIL(server->listen({ 127, 0, 0, 1 }, 0));
    server->on_ready_to_accept = [&] {
        auto socket = MUST(server->accept());
        auto* client = socket.ptr();
        client->on_ready_to_read = [client, request = ByteBuffer {}]() mutable {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            request.append(part);
            if (!StringView { request.bytes() }.contains("\r\n\r\n"sv))
                return;
            constexpr auto html = "<!doctype html><link rel=icon href='data:,'><title>Test shoreline</title><article><h1>Small seas</h1><p>Each tide leaves a different pattern of shells and seaweed on the shore.</p><input value=secret></article>"sv;
            auto response = ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", html.length(), html);
            MUST(client->write_until_depleted(response.bytes()));
            client->close();
        };
        sockets.append(move(socket));
    };
    auto url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/shore", server->local_port().value()))).value();
    dbgln("Creating a hidden browser window");
    auto& window = app->new_window({ url }, {}, Ladybird::BrowserWindow::IsPopupWindow::No, WebView::IsPrivate::No, {}, Ladybird::ShowWindow::No);
    auto& tab = *window.current_tab();
    auto* layout = tab.layout();
    auto& source = tab.view();
    tab.resize(1240, 800);
    source.resize(1240, 800);
    Ladybird::HubConnection::the().async_ui_did_start();
    auto& loop = Core::EventLoop::current();
    loop.spin_until([&] { return source.title() == "Test shoreline"sv && !source.is_loading(); });
    EXPECT(!tab.isVisible());

    dbgln("Inspecting the renderer response");
    bool completed = false;
    auto result = source.request_dot_article();
    result->when_resolved([&](String const& capture) {
        EXPECT(capture.contains("seaweed"sv));
        EXPECT(!capture.contains("secret"sv));
        completed = true;
    }).when_rejected([&](auto const&) {
        FAIL("Article request rejected");
        completed = true;
    });
    loop.spin_until([&] { return completed; });
    dbgln("Saving through the address bar");
    EXPECT(Ladybird::handle_dot_command(source, "/reading save"sv));
    loop.spin_until([] {
        auto list = Dot::answer("reading:list"sv);
        return list.has_value() && list->as_object().get_integer<u64>("total"sv).value_or(0) == 1;
    });
    auto state = Dot::answer("chat:enable"sv, MUST(JsonValue::from_string(R"({"enabled":true})"sv)));
    VERIFY(state.has_value() && state->as_object().get_bool("enabled"sv).value_or(false));
    dbgln("Opening chat in the same tab");
    EXPECT(Ladybird::handle_dot_command(source, "/ask Which plants are visible?"sv));
    QPointer<QWidget> dock;
    loop.spin_until([&] {
        dock = tab.findChild<QWidget*>(QStringLiteral("DotChatDock"));
        return !dock.isNull();
    });
    auto* panel = dock->findChild<Ladybird::WebContentView*>();
    VERIFY(panel);
    loop.spin_until([&] { return panel->url().fragment().has_value() && !panel->is_loading(); });
    EXPECT_EQ(panel->url().scheme(), "about"sv);
    EXPECT_EQ(source.url(), url);
    EXPECT(!panel->url().serialize().contains("plants"sv));
    auto hash = panel->url().fragment().value();
    VERIFY(hash.starts_with("context="sv));
    JsonObject inspect;
    inspect.set("id"sv, MUST(String::from_utf8(hash.substring_view(8))));
    auto attachment = Dot::answer("chat:inspect"sv, inspect);
    VERIFY(attachment.has_value());
    EXPECT(attachment->serialized().contains("seaweed"sv));
    EXPECT(attachment->serialized().contains("Which plants are visible?"sv));
    EXPECT(!attachment->serialized().contains("secret"sv));
    auto original_id = MUST(String::from_utf8(hash));
    EXPECT(Ladybird::handle_dot_command(source, "/tldr"sv));
    loop.spin_until([&] { return panel->url().fragment().value_or(""sv).ends_with("&summary=1"sv); });
    EXPECT(!panel->url().fragment()->starts_with(original_id));
    EXPECT_EQ(panel->url().query().value_or(""sv), "panel=1"sv);
    EXPECT_EQ(layout->count(), 2);
    EXPECT(Ladybird::handle_dot_command(source, "/panel"sv));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT(dock.isNull());
    EXPECT(!tab.isVisible());
    delete &window;
    alarm(0);
}
