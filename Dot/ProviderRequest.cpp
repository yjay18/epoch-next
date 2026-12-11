/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AK/JsonObject.h>
#include <Dot/Dot.h>
#include <Dot/ProviderRequest.h>
#include <LibCore/EventLoop.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>

namespace Dot {

struct ProviderResponse : RefCounted<ProviderResponse> {
    Optional<u32> status;
    size_t bytes { 0 };
    bool ended { false };
    ProviderChunk chunk;
    ProviderFinished finished;

    void receive(ReadonlyBytes data)
    {
        if (ended || data.is_empty() || status.value_or(0) != 200)
            return;
        // Limit bytes before crossing IPC. The Rust decoder also bounds individual events and text.
        if (data.size() > 4 * MiB - bytes) {
            finish(true);
            return;
        }
        bytes += data.size();
        while (!data.is_empty()) {
            auto part = data.trim(min<size_t>(64 * KiB, data.size()));
            chunk(part);
            data = data.slice(part.size());
        }
    }

    void finish(bool error)
    {
        if (ended)
            return;
        ended = true;
        finished(error, status);
    }
};

RefPtr<Requests::Request> stream_provider_request(URL::URL const& url, bool models, bool anthropic, ByteString const& key, ByteString const& body, ProviderChunk chunk, ProviderFinished finished)
{
    if (models != body.is_empty() || body.length() > 512 * KiB || key.length() > 4096)
        return {};
    for (auto byte : key.bytes()) {
        if (byte <= ' ' || byte > '~')
            return {};
    }
    auto client = WebView::Application::request_server_client(WebView::IsPrivate::No);
    if (client.is_error())
        return {};
    auto headers = HTTP::HeaderList::create();
    headers->set({ "Accept"sv, models ? "application/json"sv : "text/event-stream"sv });
    if (!models)
        headers->set({ "Content-Type"sv, "application/json"sv });
    if (anthropic) {
        headers->set({ "anthropic-version"sv, "2023-06-01"sv });
        headers->set({ "x-api-key"sv, key });
    } else if (!key.is_empty()) {
        headers->set({ "Authorization"sv, ByteString::formatted("Bearer {}", key) });
    }
    auto request = client.value()->start_request(models ? "GET"sv : "POST"sv, url, HTTP::Cookie::SameSiteContext::same_site(),
        *headers, body.bytes(), HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request)
        return {};
    auto response = adopt_ref(*new ProviderResponse);
    response->chunk = move(chunk);
    response->finished = move(finished);
    request->set_unbuffered_request_callbacks(
        [response](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> code, Optional<String> const&, Requests::CacheState) {
            response->status = code;
            // Do not follow redirects or expose error bodies, cookies or headers to the UI.
            if (code.value_or(0) != 200)
                response->finish(false);
        },
        [response](Requests::ResponseData data) { response->receive(data.bytes()); },
        [response](Core::ImmutableBytes data) { response->receive(data.bytes()); },
        [response](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> error) { response->finish(error.has_value()); });
    return request;
}

RefPtr<Requests::Request> request_provider(String const& preset, bool models, ByteString const& key, ByteString const& body, ProviderChunk chunk, ProviderFinished finished)
{
    JsonObject input;
    input.set("provider"sv, preset);
    input.set("models"sv, models);
    auto result = answer("chat:route"sv, move(input));
    if (!result.has_value() || !result->is_object())
        return {};
    auto const& route = result->as_object();
    auto address = route.get_string("url"sv);
    if (!address.has_value() || route.get_bool("local"sv).value_or(false) != key.is_empty())
        return {};
    auto url = URL::Parser::basic_parse(*address);
    if (!url.has_value() || (!key.is_empty() && url->scheme() != "https"sv))
        return {};
    return stream_provider_request(*url, models, route.get_bool("anthropic"sv).value_or(false), key, body, move(chunk), move(finished));
}

}
