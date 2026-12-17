/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <Epoch/BrowserTools.h>
#include <Epoch/Temporary.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/WebContentView.h>
#include <UI/Qt/WebUIPage.h>

#include <QProcess>

namespace Ladybird {

// Ladybird shares a single private BrowsingSession within each browser
// instance, including popups, workers and downloads. A fresh private session
// therefore starts with the same executable and its own temporary profile.
// Never inherit the originating URL, profile path, debug flags or command line.
QStringList epoch_temporary_arguments()
{
    return { "--temporary-profile", "--new-window", "--private", "about:temporary" };
}

void open_epoch_temporary_window(WebContentView& source)
{
    if (source.is_private() == WebView::IsPrivate::Yes) {
        show_epoch_notice(source, "Start a temporary window from a regular window");
        return;
    }
    auto launched = QProcess::startDetached(QCoreApplication::applicationFilePath(), epoch_temporary_arguments());
    if (!launched)
        show_epoch_notice(source, "Couldn’t open a temporary window");
}

class TemporaryPage final : public WebUIPage {
public:
    TemporaryPage(u64 id, bool isolated)
        : WebUIPage(id)
        , m_isolated(isolated)
    {
    }

    virtual void received_message(String const& name, JsonValue const& data) override
    {
        if (name != "epoch:call"sv || !data.is_object())
            return;
        auto const& request = data.as_object();
        JsonObject reply;
        reply.set("id"sv, request.get("id"sv).value_or(JsonValue {}));
        reply.set("ok"sv, request.get_string("method"sv) == "temporary:status"sv);
        reply.set("result"sv, m_isolated);
        send_message("epoch:reply"_string, move(reply));
    }

private:
    bool m_isolated;
};

void register_epoch_temporary_page(WebUIPages& pages)
{
    auto const& options = Application::browser_options();
    bool isolated = Application::the().profile_is_temporary() && options.new_window == WebView::NewWindow::Private
        && options.urls.size() == 1 && options.urls[0].serialize() == "about:temporary"sv;
    // Unlike the regular macOS app, a disposable instance must exit after
    // the last window closes. The Hub then removes its own temporary root.
    if (isolated)
        QApplication::setQuitOnLastWindowClosed(true);
    pages.register_page("temporary"_string, "Temporary browsing"_string, [isolated](u64 id, WebView::IsPrivate privacy) -> NonnullOwnPtr<WebUIPage> {
        return make<TemporaryPage>(id, isolated && privacy == WebView::IsPrivate::Yes);
    });
}

}
