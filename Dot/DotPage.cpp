/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Dot.h>
#include <Dot/DotPage.h>

namespace Ladybird {

void DotPage::received_message(String const& name, JsonValue const&)
{
    if (auto answer = Dot::answer(name); answer.has_value())
        send_message(name, answer.release_value());
}

void register_dot_pages(WebUIPages& pages)
{
    pages.register_page("dot"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id);
    });
}

}
