/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/TabHost.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/BrowserWindow.h>
#include <UI/Qt/Tab.h>
#include <UI/Qt/WebContentView.h>

namespace Ladybird {

// Adopt the existing view, including its document, navigation stack,
// editing session and compositor. No second view or load is needed.
Tab::Tab(BrowserWindow* window, WebContentView& existing)
    : QWidget(window)
    , WebView::SettingsObserver(Application::settings())
    , m_window(window)
{
    create_tab_shell();
    m_view = &existing;
    m_view->setParent(this);
    m_view->setAcceptDrops(true);
    initialize({});
}

Tab& EpochTabHost::adopt(BrowserWindow& host, WebContentView& view)
{
    VERIFY(host.is_private() == view.is_private());
    VERIFY(!view.session_tab_id().has_value());
    view.on_open_new_view = nullptr;
    auto* tab = new Tab(&host, view);
    host.insert_new_tab(*tab, Web::HTML::ActivateTab::Yes, BrowserWindow::TabLocation::after_current_tab(), {});
    view.on_url_change(view.displayed_url());
    view.on_title_change(view.title());
    view.show();
    view.setFocus();
    return *tab;
}

}
