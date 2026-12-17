/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibRequests/Request.h>

namespace Epoch {

// A single already-approved GET. No redirect, credentials, cache or extra headers.
using SourceFinished = Function<void(Optional<u32>, ByteString)>;
RefPtr<Requests::Request> read_research_source(URL::URL const&, SourceFinished);
Optional<URL::URL> research_address(String const&);

}
