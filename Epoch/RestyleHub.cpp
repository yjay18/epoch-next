/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <Epoch/Epoch.h>
#include <Epoch/RestyleHub.h>
#include <LibURL/Origin.h>

namespace Epoch {
namespace {

constexpr size_t MAX_HUB_RESTYLES = 200;
constexpr size_t MAX_HUB_CSS_BYTES = 16 * 1024;

static HashMap<String, String>& active_styles()
{
    static NeverDestroyed<HashMap<String, String>> s_styles;
    return *s_styles;
}

}

void set_restyle_styles(Vector<String> origins, Vector<String> css_list)
{
    auto& styles = active_styles();
    styles.clear();
    auto count = min(min(origins.size(), css_list.size()), MAX_HUB_RESTYLES);
    for (size_t i = 0; i < count; ++i) {
        if (origins[i].is_empty() || css_list[i].is_empty() || css_list[i].bytes().size() > MAX_HUB_CSS_BYTES)
            continue;
        styles.set(move(origins[i]), move(css_list[i]));
    }
}

Optional<String> restyle_css_for_navigation(URL::URL const& url)
{
    auto const& styles = active_styles();
    if (styles.is_empty() || !url.scheme().is_one_of("http"sv, "https"sv) || url.includes_credentials())
        return {};
    auto serialized = url.serialize();
    if (serialized.bytes().size() > 4096)
        return {};
    auto origin = url.origin().serialize();
    auto it = styles.find(origin);
    if (it == styles.end())
        return {};
    JsonObject query;
    query.set("url"sv, move(serialized));
    query.set("title"sv, String {});
    auto verdict = Epoch::answer("restyle:urlAllowed"sv, move(query));
    if (!verdict.has_value() || !verdict->is_object() || !verdict->as_object().get_bool("allowed"sv).value_or(false))
        return {};
    return it->value;
}

}
