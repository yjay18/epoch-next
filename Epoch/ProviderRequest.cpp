/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>
#include <Epoch/ProviderRequest.h>
#include <Epoch/ProviderStream.h>
#include <LibCore/EventLoop.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>

namespace Epoch {

RefPtr<Requests::Request> stream_provider_request(URL::URL const& url, StringView kind, bool anthropic, ByteString const& key, ByteString const& body, ProviderChunk chunk, ProviderFinished finished, StringView key_header, StringView api_revision, StringView session_header, ByteString const& session_id)
{
    bool is_models = kind == "models"sv;
    bool is_images = kind == "images"sv;
    if (!is_models && kind != "chat"sv && !is_images)
        return {};
    size_t body_limit = is_models ? 0 : (is_images ? 64 * KiB : 8 * MiB);
    if ((is_models != body.is_empty()) || body.length() > body_limit || key.length() > 4096 || session_id.length() > 256)
        return {};
    for (auto byte : key.bytes()) {
        if (byte <= ' ' || byte > '~')
            return {};
    }
    for (auto byte : session_id.bytes()) {
        if (byte <= ' ' || byte > '~')
            return {};
    }
    auto client = WebView::Application::request_server_client(WebView::IsPrivate::No);
    if (client.is_error())
        return {};
    auto headers = HTTP::HeaderList::create();
    headers->set({ "Accept"sv, kind == "chat"sv ? "text/event-stream"sv : "application/json"sv });
    if (!is_models)
        headers->set({ "Content-Type"sv, "application/json"sv });
    if (anthropic) {
        headers->set({ "anthropic-version"sv, "2023-06-01"sv });
        headers->set({ "x-api-key"sv, key });
    } else if (key_header == "x-goog-api-key"sv && !key.is_empty()) {
        headers->set({ "x-goog-api-key"sv, key });
        if (!api_revision.is_empty())
            headers->set({ "Api-Revision"sv, api_revision });
    } else if (!key.is_empty()) {
        headers->set({ "Authorization"sv, ByteString::formatted("Bearer {}", key) });
    }
    if (!is_models && !session_id.is_empty() && session_header.is_one_of("CommandCode-Session-Id"sv, "x-opencode-session"sv))
        headers->set({ session_header, session_id });
    auto request = client.value()->start_request(is_models ? "GET"sv : "POST"sv, url, HTTP::Cookie::SameSiteContext::same_site(),
        *headers, body.bytes(), HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request)
        return {};
    size_t max_bytes = is_images ? 16 * MiB : ProviderStream::DEFAULT_MAX_BYTES;
    auto response = adopt_ref(*new ProviderStream(move(chunk), move(finished), max_bytes));
    request->set_unbuffered_request_callbacks(
        [response](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> code, Optional<String> const&, Requests::CacheState) {
            response->headers(code);
        },
        [response](Requests::ResponseData data) { response->receive(data.bytes()); },
        [response](Core::ImmutableBytes data) { response->receive(data.bytes()); },
        [response](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> error) { response->finish(error.has_value()); });
    return request;
}

RefPtr<Requests::Request> request_provider(String const& preset, StringView kind, ByteString const& key, ByteString const& body, ProviderChunk chunk, ProviderFinished finished, ByteString const& session_id)
{
    JsonObject input;
    input.set("provider"sv, preset);
    input.set("kind"sv, kind);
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
    return stream_provider_request(*url, kind, route.get_bool("anthropic"sv).value_or(false), key, body, move(chunk), move(finished),
        route.get_string("keyHeader"sv).value_or(String {}), route.get_string("apiRevision"sv).value_or(String {}),
        route.get_string("sessionHeader"sv).value_or(String {}), session_id);
}

}
