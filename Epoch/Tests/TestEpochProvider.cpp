/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#include "HeadlessTest.h"
#include <AK/StringBuilder.h>
#include <Epoch/ProviderRequest.h>
#include <Epoch/ProviderStream.h>
#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>

TEST_CASE(provider_stream_reaches_the_caller_before_the_server_finishes)
{
    Test::HeadlessTestEnvironment environment { "TestEpochProvider"sv, 30 };
    StringView arguments[] { "--temporary-profile"sv };
    auto app = TRY_OR_FAIL(environment.create_application(arguments));
    auto server = TRY_OR_FAIL(Core::TCPServer::try_create());
    TRY_OR_FAIL(server->listen({ 127, 0, 0, 1 }, 0));
    auto url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/v1/chat/completions", server->local_port().value()))).value();

    constexpr auto first = "data: {\"choices\":[{\"delta\":{\"content\":\"tide\"}}]}\n\n"sv;
    constexpr auto last = "data: [DONE]\n\n"sv;
    OwnPtr<Core::TCPSocket> client;
    StringBuilder request_text;
    StringBuilder received;
    bool started = false;
    bool finished = false;
    bool sent_end = false;
    server->on_ready_to_accept = [&] {
        client = MUST(server->accept());
        client->on_ready_to_read = [&] {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            request_text.append(StringView { part });
            if (started || !request_text.string_view().ends_with("\r\n\r\n{}"sv))
                return;
            started = true;
            auto headers = MUST(String::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n{:x}\r\n", first.length()));
            MUST(client->write_until_depleted(headers.bytes()));
            MUST(client->write_until_depleted(first.bytes()));
            MUST(client->write_until_depleted("\r\n"sv.bytes()));
            // The final event is intentionally withheld until the actual network process
            // delivers the first one to our callback. A buffered implementation times out.
        };
    };
    auto request = Epoch::stream_provider_request(url, false, false, {}, "{}"sv, [&](ReadonlyBytes part) {
        received.append(StringView { part });
        if (!sent_end && received.string_view() == first) {
            sent_end = true;
            auto end = MUST(String::formatted("{:x}\r\n{}\r\n0\r\n\r\n", last.length(), last));
            MUST(client->write_until_depleted(end.bytes()));
            client->close();
        }
    }, [&](bool network_error, Optional<u32> status) {
        EXPECT(!network_error);
        EXPECT_EQ(status.value_or(0), 200u);
        finished = true;
    });
    VERIFY(request);
    Core::EventLoop::current().spin_until([&] { return finished; });
    EXPECT(sent_end);
    EXPECT(received.string_view().ends_with(last));
    EXPECT(request_text.string_view().starts_with("POST /v1/chat/completions HTTP/"sv));
    EXPECT(!request_text.string_view().contains("Authorization:"sv, CaseSensitivity::CaseInsensitive));
    EXPECT(!request_text.string_view().contains("Cookie:"sv, CaseSensitivity::CaseInsensitive));
    EXPECT(!Epoch::request_provider("https://example.test"_string, false, {}, "{}"sv, {}, {}));
    EXPECT(!Epoch::request_provider("ollama"_string, true, "must-never-send"sv, {}, {}, {}));
    EXPECT(!Epoch::request_provider("openai"_string, true, {}, {}, {}, {}));
    EXPECT(!Epoch::request_provider("openai"_string, true, "bad\r\nheader"sv, {}, {}, {}));
}

TEST_CASE(provider_stream_handles_body_events_before_headers)
{
    for (auto code : { 200u, 302u, 403u, 503u }) {
        StringBuilder text;
        size_t finished = 0;
        auto stream = adopt_ref(*new Epoch::ProviderStream([&](ReadonlyBytes bytes) {
            EXPECT(bytes.size() <= 65536);
            text.append(StringView { bytes });
        }, [&](bool network_error, Optional<u32> status) {
            EXPECT(!network_error);
            EXPECT_EQ(status.value_or(0), code);
            ++finished;
        }));
        stream->receive("data: {"sv.bytes());
        stream->receive("\"text\":"sv.bytes());
        EXPECT(text.is_empty());
        stream->headers(code);
        stream->receive("\"ready\"}\n\n"sv.bytes());
        stream->finish(false);
        stream->receive("late"sv.bytes());
        stream->finish(true);
        EXPECT_EQ(finished, 1u);
        if (code == 200u)
            EXPECT_EQ(text.string_view(), "data: {\"text\":\"ready\"}\n\n"sv);
        else
            EXPECT(text.is_empty());
    }
}

TEST_CASE(provider_drops_early_bytes_if_the_request_fails_or_exceeds_its_budget)
{
    for (auto oversize : { false, true }) {
        bool done = false;
        auto stream = adopt_ref(*new Epoch::ProviderStream([](ReadonlyBytes) { FAIL("Unexpected provider data"); }, [&](bool error, Optional<u32> status) {
            EXPECT(!done && error && !status.has_value());
            done = true;
        }));
        stream->receive("data: {"sv.bytes());
        if (oversize) {
            auto data = ByteString::repeated('x', 4 * 1024 * 1024);
            stream->receive(data.bytes());
        } else
            stream->finish(true);
        stream->headers(200u);
        EXPECT(done);
    }
}
