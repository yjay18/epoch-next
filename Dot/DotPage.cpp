/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/Dot.h>
#include <Dot/DotPage.h>
#include <LibURL/Parser.h>
#include <UI/Qt/Application.h>

#include <QMenu>

namespace Ladybird {

static void sync_dot_new_tab_page_url()
{
    auto& settings = Application::settings();
    if (auto next = Dot::synced_new_tab_url(settings.new_tab_page_url().serialize()); next.has_value()) {
        if (auto parsed = URL::Parser::basic_parse(*next); parsed.has_value())
            settings.set_new_tab_page_url(parsed.release_value());
    }
}

void DotPage::received_message(String const& name, JsonValue const& data)
{
    if (auto answer = Dot::answer(name, data); answer.has_value()) {
        if (name == "setDotSettings"sv)
            sync_dot_new_tab_page_url();
        send_message(name, answer.release_value());
    }
}

void register_dot_pages(WebUIPages& pages)
{
    sync_dot_new_tab_page_url();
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
