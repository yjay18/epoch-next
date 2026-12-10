/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Dot.h>
#include <Dot/DotPage.h>

#include <QMenu>

namespace Ladybird {

void DotPage::received_message(String const& name, JsonValue const& data)
{
    if (auto answer = Dot::answer(name, data); answer.has_value())
        send_message(name, answer.release_value());
}

void register_dot_pages(WebUIPages& pages)
{
    pages.register_page("dot"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id);
    });
    pages.register_page("dot-settings"_string, "Dot"_string, [](u64 web_ui_id, WebView::IsPrivate) -> NonnullOwnPtr<WebUIPage> {
        return make<DotPage>(web_ui_id);
    });
}

void adjust_dot_help_menu(QMenu& help_menu)
{
    if (Dot::shows_feedback_menu())
        return;

    auto actions = help_menu.actions();
    for (int i = 0; i < actions.size(); ++i) {
        if (actions[i]->text() != QStringLiteral("Send Feedback"))
            continue;
        help_menu.removeAction(actions[i]);
        if (i + 1 < actions.size() && actions[i + 1]->isSeparator())
            help_menu.removeAction(actions[i + 1]);
        break;
    }
}

}
