/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <Epoch/Epoch.h>
#include <Epoch/Identity.h>
#include <LibWebView/Profile.h>

namespace Epoch {

inline JsonObject profile_defaults()
{
    JsonObject data;
    data.set("primary"sv, MUST(String::from_utf8(WebView::DEFAULT_PROFILE_NAME)));
    return data;
}

inline Optional<ByteString> preferred_profile(ByteString const& root)
{
    auto path = String::from_utf8(root.view());
    if (path.is_error())
        return {};
    auto data = profile_defaults();
    data.set("root"sv, path.release_value());
    auto value = answer("profiles:startup"sv, move(data));
    if (!value.has_value() || !value->is_string() || !WebView::Profile::is_valid_name(value->as_string()))
        return {};
    return value->as_string().to_byte_string();
}

inline bool profile_paths_available(StringView identifier, WebView::ProfileRoots const& roots)
{
    if (identifier.length() != 34 || !identifier.starts_with("p-"sv))
        return true;
    JsonArray locations;
    for (auto const* root : { &roots.data, &roots.config, &roots.cache, &roots.runtime }) {
        auto base = LexicalPath::join(*root, EPOCH_DATA_DIRECTORY_NAME ""sv).string();
        auto path = String::from_utf8(base.view());
        if (path.is_error())
            return false;
        locations.must_append(path.release_value());
    }
    auto key = String::from_utf8(identifier);
    if (key.is_error())
        return false;
    auto data = profile_defaults();
    data.set("id"sv, key.release_value());
    data.set("roots"sv, move(locations));
    auto result = answer("profiles:paths"sv, move(data));
    return result.has_value() && result->is_bool() && result->as_bool();
}

// Empty handovers normally create a fresh tab. In a multiple-profile
// installation, switching to an existing identity should only focus it.
inline bool focus_existing_profile()
{
    auto answer = Epoch::answer("profiles:focus"sv, profile_defaults());
    return answer.has_value() && answer->is_bool() && answer->as_bool();
}

}
