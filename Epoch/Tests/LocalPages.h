/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/Socket.h>
#include <LibCore/TCPServer.h>
#include <LibURL/Parser.h>

namespace Ladybird {

// A fresh loopback origin for real renderer tests. Never follow requests
// elsewhere or serve files from the machine.
class LocalPages {
public:
    explicit LocalPages(Function<ByteString(StringView)> page)
        : m_page(move(page))
        , m_server(MUST(Core::TCPServer::try_create()))
    {
        MUST(m_server->listen({ 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto socket = MUST(m_server->accept());
            auto* client = socket.ptr();
            client->on_ready_to_read = [this, client, request = ByteBuffer {}]() mutable {
                u8 buffer[8192];
                auto part = client->read_some(buffer);
                if (part.is_error() || part.value().is_empty() || request.size() > 32768) {
                    client->close();
                    return;
                }
                request.append(part.value());
                auto text = StringView { request.bytes() };
                if (!text.contains("\r\n\r\n"sv))
                    return;
                auto words = text.split_view(' ');
                if (words.size() > 1 && on_request)
                    on_request(words[1], text);
                auto html = words.size() > 1 && words[0] == "GET"sv ? m_page(words[1]) : ByteString {};
                auto response = ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nCache-Control: no-store\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", html.length(), html);
                (void)client->write_until_depleted(response.bytes());
                client->close();
            };
            m_sockets.append(move(socket));
        };
    }

    URL::URL url(StringView path) const
    {
        return URL::Parser::basic_parse(MUST(String::formatted("http://127.0.0.1:{}{}", m_server->local_port().value(), path))).value();
    }

    Function<void(StringView, StringView)> on_request;

private:
    Function<ByteString(StringView)> m_page;
    NonnullRefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_sockets;
};

}
