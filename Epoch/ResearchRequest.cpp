/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/ResearchRequest.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>

namespace Epoch {

namespace {

struct Source : RefCounted<Source> {
    SourceFinished finish;
    ByteBuffer content;
    Optional<u32> status;
    bool accepted { false };

    void complete(bool ok)
    {
        if (!finish)
            return;
        auto done = move(finish);
        done(status, ok && accepted ? ByteString::copy(content.bytes()) : ByteString {});
    }

    void headers(HTTP::HeaderList const& headers, Optional<u32> code)
    {
        if (!finish)
            return;
        status = code;
        auto type = headers.get("Content-Type"sv).value_or(ByteString {}).to_lowercase();
        auto mime = type.view().substring_view(0, type.find(';').value_or(type.length())).trim_whitespace();
        if (code != 200u || headers.contains("Content-Disposition"sv) || mime != "text/html"sv
            || (type.contains("charset="sv) && !type.contains("utf-8"sv) && !type.contains("utf8"sv) && !type.contains("us-ascii"sv)))
            return complete(false);
        accepted = true;
    }

    void receive(ReadonlyBytes bytes)
    {
        // The body pipe and the response headers are delivered independently.
        // Buffer either order and release the bytes only after both checks pass.
        if (!finish || bytes.is_empty())
            return;
        if (bytes.size() > MiB - content.size() || content.try_append(bytes).is_error())
            complete(false);
    }
};

}

Optional<URL::URL> research_address(String const& address)
{
    JsonObject input;
    input.set("url"sv, address);
    auto result = answer("research:address"sv, move(input));
    if (!result.has_value() || !result->is_object() || result->as_object().get_string("url"sv) != address)
        return {};
    auto url = URL::Parser::basic_parse(address);
    if (!url.has_value() || url->scheme() != "https"sv || url->includes_credentials() || url->serialize() != address || url->fragment().has_value())
        return {};
    return url;
}

RefPtr<Requests::Request> read_research_source(URL::URL const& url, SourceFinished finish)
{
    auto client = WebView::Application::request_server_client(WebView::IsPrivate::No);
    if (client.is_error())
        return {};
    auto headers = HTTP::HeaderList::create();
    headers->set({ "Accept"sv, "text/html"sv });
    auto request = client.value()->start_request("GET"sv, url, HTTP::Cookie::SameSiteContext::same_site(), *headers, {},
        HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request)
        return {};
    auto source = adopt_ref(*new Source);
    source->finish = move(finish);
    request->set_unbuffered_request_callbacks(
        [source](NonnullRefPtr<HTTP::HeaderList> headers, Optional<u32> code, Optional<String> const&, Requests::CacheState) {
            source->headers(*headers, code);
        },
        [source](Requests::ResponseData data) { source->receive(data.bytes()); },
        [source](Core::ImmutableBytes data) { source->receive(data.bytes()); },
        [source](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> error) { source->complete(!error.has_value()); });
    return request;
}

}
