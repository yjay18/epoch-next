/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/BrowserTools.h>
#include <Epoch/Handoff.h>
#include <LibURL/URL.h>
#include <QApplication>
#include <QMenu>
#include <QPointer>
#include <UI/Qt/WebContentView.h>

#import <Cocoa/Cocoa.h>
#import <UI/Qt/Conversions.h>

namespace Ladybird {

static NSURL* electron_epoch()
{
    return [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier:@"com.yuuv.epochbrowser"];
}

bool electron_epoch_installed()
{
    return electron_epoch() != nil;
}

// Epoch Browser keeps history, so private pages, and addresses with a password in them, stay here.
static bool can_hand_off(WebContentView& view, URL::URL const& url)
{
    return view.is_private() == WebView::IsPrivate::No && url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials();
}

void open_in_electron_epoch(WebContentView& view, URL::URL const& url)
{
    if (!can_hand_off(view, url))
        return show_epoch_notice(view, "Open a regular web page first");
    auto* application = electron_epoch();
    if (application == nil)
        return show_epoch_notice(view, "Epoch Browser was not found on this Mac");
    QPointer<WebContentView> source(&view);
    [[NSWorkspace sharedWorkspace] openURLs:@[ url_to_ns_url(url) ]
                       withApplicationAtURL:application
                              configuration:[NSWorkspaceOpenConfiguration configuration]
                          completionHandler:^(NSRunningApplication* opened, NSError* error) {
                              if (opened != nil && error == nil)
                                  return;
                              QMetaObject::invokeMethod(qApp, [source] {
                                  if (source)
                                      show_epoch_notice(*source, "Epoch Browser did not open");
                              });
                          }];
}

void add_electron_epoch_action(QMenu& menu, RemoteView& view, URL::URL const& url)
{
    auto* page = dynamic_cast<WebContentView*>(&view);
    if (!page || !can_hand_off(*page, url) || electron_epoch() == nil)
        return;
    QObject::connect(menu.addAction("Open link in Epoch Browser"), &QAction::triggered, &menu, [id = view.view_id(), url] {
        if (auto* page = dynamic_cast<WebContentView*>(RemoteView::find(id)))
            open_in_electron_epoch(*page, url);
    });
}

}
