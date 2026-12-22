/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "../../Tests/LibWebView/HeadlessTest.h"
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
    auto request = Epoch::stream_provider_request(url, "chat"sv, false, {}, "{}"sv, [&](ReadonlyBytes part) {
        received.append(StringView { part });
        if (!sent_end && received.string_view() == first) {
            sent_end = true;
            auto end = MUST(String::formatted("{:x}\r\n{}\r\n0\r\n\r\n", last.length(), last));
            MUST(client->write_until_depleted(end.bytes()));
            client->close();
        }
    }, [&](bool network_error, Optional<u32> status, ByteString error_body) {
        EXPECT(!network_error);
        EXPECT_EQ(status.value_or(0), 200u);
        EXPECT(error_body.is_empty());
        finished = true;
    });
    VERIFY(request);
    Core::EventLoop::current().spin_until([&] { return finished; });
    EXPECT(sent_end);
    EXPECT(received.string_view().ends_with(last));
    EXPECT(request_text.string_view().starts_with("POST /v1/chat/completions HTTP/"sv));
    EXPECT(!request_text.string_view().contains("Authorization:"sv, CaseSensitivity::CaseInsensitive));
    EXPECT(!request_text.string_view().contains("Cookie:"sv, CaseSensitivity::CaseInsensitive));

    // Also test the images route over the loopback TCPServer.
    auto image_url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/v1/images/generations", server->local_port().value()))).value();
    StringBuilder image_req_text;
    StringBuilder image_received;
    bool image_finished = false;
    bool image_responded = false;
    server->on_ready_to_accept = [&] {
        client = MUST(server->accept());
        client->on_ready_to_read = [&] {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            image_req_text.append(StringView { part });
            if (image_responded || !image_req_text.string_view().ends_with("\r\n\r\n{\"model\":\"gpt-image-1\"}"sv))
                return;
            image_responded = true;
            auto resp = "{\"data\":[{\"b64_json\":\"AA==\"}]}"sv;
            auto http = MUST(String::formatted("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", resp.length(), resp));
            MUST(client->write_until_depleted(http.bytes()));
            client->close();
        };
    };
    auto image_request = Epoch::stream_provider_request(image_url, "images"sv, false, "test-key"sv, "{\"model\":\"gpt-image-1\"}"sv,
        [&](ReadonlyBytes part) { image_received.append(StringView { part }); },
        [&](bool network_error, Optional<u32> status, ByteString error_body) {
            EXPECT(!network_error);
            EXPECT_EQ(status.value_or(0), 200u);
            EXPECT(error_body.is_empty());
            image_finished = true;
        });
    VERIFY(image_request);
    Core::EventLoop::current().spin_until([&] { return image_finished; });
    EXPECT(image_req_text.string_view().starts_with("POST /v1/images/generations HTTP/"sv));
    EXPECT(image_req_text.string_view().contains("Accept: application/json"sv, CaseSensitivity::CaseInsensitive));
    EXPECT(image_req_text.string_view().contains("Authorization: Bearer test-key"sv));
    EXPECT_EQ(image_received.string_view(), "{\"data\":[{\"b64_json\":\"AA==\"}]}"sv);

    // Also test Gemini Interactions image header mode (x-goog-api-key + Api-Revision, no Authorization).
    auto gemini_url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/v1beta/interactions", server->local_port().value()))).value();
    StringBuilder gemini_req_text;
    StringBuilder gemini_received;
    bool gemini_finished = false;
    bool gemini_responded = false;
    server->on_ready_to_accept = [&] {
        client = MUST(server->accept());
        client->on_ready_to_read = [&] {
            u8 buffer[8192];
            auto part = MUST(client->read_some(buffer));
            if (part.is_empty()) {
                client->close();
                return;
            }
            gemini_req_text.append(StringView { part });
            if (gemini_responded || !gemini_req_text.string_view().ends_with("\r\n\r\n{\"model\":\"gemini-3.1-flash-image\"}"sv))
                return;
            gemini_responded = true;
            auto resp = "{\"status\":\"completed\",\"steps\":[]}"sv;
            auto http = MUST(String::formatted("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", resp.length(), resp));
            MUST(client->write_until_depleted(http.bytes()));
            client->close();
        };
    };
    auto gemini_request = Epoch::stream_provider_request(gemini_url, "images"sv, false, "gem-key"sv, "{\"model\":\"gemini-3.1-flash-image\"}"sv,
        [&](ReadonlyBytes part) { gemini_received.append(StringView { part }); },
        [&](bool network_error, Optional<u32> status, ByteString error_body) {
            EXPECT(!network_error);
            EXPECT_EQ(status.value_or(0), 200u);
            EXPECT(error_body.is_empty());
            gemini_finished = true;
        },
        "x-goog-api-key"sv, "2026-05-20"sv);
    VERIFY(gemini_request);
    Core::EventLoop::current().spin_until([&] { return gemini_finished; });
    EXPECT(gemini_req_text.string_view().starts_with("POST /v1beta/interactions HTTP/"sv));
    EXPECT(gemini_req_text.string_view().contains("x-goog-api-key: gem-key"sv));
    EXPECT(gemini_req_text.string_view().contains("Api-Revision: 2026-05-20"sv));
    EXPECT(!gemini_req_text.string_view().contains("Authorization:"sv, CaseSensitivity::CaseInsensitive));
    EXPECT_EQ(gemini_received.string_view(), "{\"status\":\"completed\",\"steps\":[]}"sv);

    // Also test session headers are emitted only when explicitly named and never for other providers.
    auto check_session_header = [&](StringView session_header, StringView expected_header) {
        auto chat_url = URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}/v1/chat/completions", server->local_port().value()))).value();
        StringBuilder req_text;
        bool done = false;
        bool responded = false;
        server->on_ready_to_accept = [&] {
            client = MUST(server->accept());
            client->on_ready_to_read = [&] {
                u8 buffer[8192];
                auto part = MUST(client->read_some(buffer));
                if (part.is_empty()) {
                    client->close();
                    return;
                }
                req_text.append(StringView { part });
                if (responded || !req_text.string_view().ends_with("\r\n\r\n{}"sv))
                    return;
                responded = true;
                auto sse = "data: [DONE]\n\n"sv;
                auto http = MUST(String::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", sse.length(), sse));
                MUST(client->write_until_depleted(http.bytes()));
                client->close();
            };
        };
        auto req = Epoch::stream_provider_request(chat_url, "chat"sv, false, "sess-key"sv, "{}"sv,
            [](ReadonlyBytes) { },
            [&](bool network_error, Optional<u32> status, ByteString) {
                EXPECT(!network_error);
                EXPECT_EQ(status.value_or(0), 200u);
                done = true;
            },
            {}, {}, session_header, "11111111-2222-3333-4444-555555555555"sv);
        VERIFY(req);
        Core::EventLoop::current().spin_until([&] { return done; });
        if (expected_header.is_empty()) {
            EXPECT(!req_text.string_view().contains("CommandCode-Session-Id:"sv, CaseSensitivity::CaseInsensitive));
            EXPECT(!req_text.string_view().contains("x-opencode-session:"sv, CaseSensitivity::CaseInsensitive));
        } else {
            EXPECT(req_text.string_view().contains(MUST(String::formatted("{}: 11111111-2222-3333-4444-555555555555", expected_header))));
        }
    };
    check_session_header("CommandCode-Session-Id"sv, "CommandCode-Session-Id"sv);
    check_session_header("x-opencode-session"sv, "x-opencode-session"sv);
    check_session_header({}, {});
    EXPECT(!Epoch::stream_provider_request(url, "chat"sv, false, "k"sv, "{}"sv, {}, {}, {}, {}, "CommandCode-Session-Id"sv, "bad\r\nid"sv));

    EXPECT(!Epoch::request_provider("https://example.test"_string, "chat"sv, {}, "{}"sv, {}, {}));
    EXPECT(!Epoch::request_provider("ollama"_string, "models"sv, "must-never-send"sv, {}, {}, {}));
    EXPECT(!Epoch::request_provider("ollama"_string, "images"sv, {}, "{}"sv, {}, {}));
    EXPECT(!Epoch::request_provider("anthropic"_string, "images"sv, "k"sv, "{}"sv, {}, {}));
    EXPECT(!Epoch::request_provider("openai"_string, "models"sv, {}, {}, {}, {}));
    EXPECT(!Epoch::request_provider("openai"_string, "models"sv, "bad\r\nheader"sv, {}, {}, {}));
}

TEST_CASE(provider_stream_handles_body_events_before_headers)
{
    for (auto code : { 200u, 302u, 400u, 403u, 422u, 503u }) {
        StringBuilder text;
        ByteString err_body;
        size_t finished = 0;
        auto stream = adopt_ref(*new Epoch::ProviderStream([&](ReadonlyBytes bytes) {
            EXPECT(bytes.size() <= 65536);
            text.append(StringView { bytes });
        }, [&](bool network_error, Optional<u32> status, ByteString body) {
            EXPECT(!network_error);
            EXPECT_EQ(status.value_or(0), code);
            err_body = move(body);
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
        if (code == 200u) {
            EXPECT_EQ(text.string_view(), "data: {\"text\":\"ready\"}\n\n"sv);
            EXPECT(err_body.is_empty());
        } else if (code == 400u || code == 422u) {
            EXPECT(text.is_empty());
            EXPECT_EQ(err_body, "data: {\"text\":\"ready\"}\n\n"sv);
        } else {
            EXPECT(text.is_empty());
            EXPECT(err_body.is_empty());
        }
    }
}

TEST_CASE(provider_drops_early_bytes_if_the_request_fails_or_exceeds_its_budget)
{
    for (auto oversize : { false, true }) {
        bool done = false;
        auto stream = adopt_ref(*new Epoch::ProviderStream([](ReadonlyBytes) { FAIL("Unexpected provider data"); }, [&](bool error, Optional<u32> status, ByteString body) {
            EXPECT(!done && error && !status.has_value() && body.is_empty());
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
