/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibRequests/Request.h>

namespace Epoch {

// This adapter runs in the Hub. Its caller resolves the preset in Rust, without a URL or
// headers from a page. An absent request means it could not be started.
using ProviderChunk = Function<void(ReadonlyBytes)>;
using ProviderFinished = Function<void(bool network_error, Optional<u32> status, ByteString error_body)>;
RefPtr<Requests::Request> stream_provider_request(URL::URL const&, StringView kind, bool anthropic, ByteString const& key, ByteString const& body, ProviderChunk, ProviderFinished, StringView key_header = {}, StringView api_revision = {}, StringView session_header = {}, ByteString const& session_id = {});
RefPtr<Requests::Request> request_provider(String const& preset, StringView kind, ByteString const& key, ByteString const& body, ProviderChunk, ProviderFinished, ByteString const& session_id = {});

}
