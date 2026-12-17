/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/VideoMenu.h>
#include <LibCore/Promise.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/StringUtils.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

#include <QMenu>
#include <QPointer>

namespace Ladybird {

static bool can_select_video(WebContentView& view)
{
    auto* window = qobject_cast<BrowserWindow*>(view.window());
    return window && window == Application::the().active_window_if_any() && window->current_tab()
        && &window->view() == &view && view.isVisible() && !window->isMinimized() && !view.is_loading()
        && view.is_private() == WebView::IsPrivate::No && view.view_id() && view.web_content_pid() > 0
        && !view.tab_indicator_visible(WebView::TabIndicator::UsingCamera) && !view.tab_indicator_visible(WebView::TabIndicator::UsingMicrophone)
        && view.url().scheme().is_one_of("http"sv, "https"sv) && !view.url().includes_credentials();
}

void show_epoch_videos(WebContentView& view)
{
    if (!can_select_video(view)) {
        show_epoch_notice(view, "Open a video in a regular web tab first");
        return;
    }
    QPointer<WebContentView> source(&view);
    auto current = [source, url = view.url(), pid = view.web_content_pid()] {
        return source && can_select_video(*source) && source->web_content_pid() == pid && source->url() == url;
    };
    auto changed = [source] {
        if (source)
            show_epoch_notice(*source, "The video changed. Open Picture in Picture again.");
    };
    view.request_epoch_page_tool("videos"_string)->when_resolved([source, current, changed](String const& result) {
                                                   if (!current())
                                                       return;
                                                   auto raw = JsonValue::from_string(result);
                                                   if (raw.is_error() || !raw.value().is_array() || raw.value().as_array().is_empty()) {
                                                       show_epoch_notice(*source, "No visible video here supports Picture in Picture");
                                                       return;
                                                   }
                                                   auto* menu = new QMenu(source);
                                                   menu->setObjectName("epochVideoMenu");
                                                   menu->setTitle("Picture in Picture");
                                                   menu->setAttribute(Qt::WA_DeleteOnClose);
                                                   QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
                                                   menu->addSection("Picture in Picture");
                                                   for (auto const& item : raw.value().as_array().values()) {
                                                       if (!item.is_object())
                                                           continue;
                                                       auto token = item.as_object().get_string("token"sv);
                                                       auto label = item.as_object().get_string("label"sv);
                                                       if (!token.has_value() || !label.has_value())
                                                           continue;
                                                       auto* action = menu->addAction(qstring_from_ak_string(*label));
                                                       QObject::connect(action, &QAction::triggered, source, [source, current, changed, token = token.release_value()] {
                                                           if (!current())
                                                               return;
                                                           source->request_epoch_page_tool(MUST(String::formatted("pip:{}", token)))->when_resolved([changed](String const& response) {
                                                                                                                                      if (response != "ok"sv)
                                                                                                                                          changed();
                                                                                                                                  })
                                                               .when_rejected([changed](auto const&) { changed(); });
                                                       });
                                                   }
                                                   menu->popup(source->mapToGlobal(QPoint(50, 0)));
                                               })
        .when_rejected([changed](auto const&) { changed(); });
}

}
