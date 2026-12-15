/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <Dot/BrowserTools.h>
#include <Dot/Handoff.h>
#include <LibURL/URL.h>
#include <QApplication>
#include <QMenu>
#include <QPointer>
#include <UI/Qt/WebContentView.h>

#import <Cocoa/Cocoa.h>
#import <UI/Qt/Conversions.h>

namespace Ladybird {

static NSURL* electron_dot()
{
    return [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier:@"com.yuuv.epochbrowser"];
}

bool electron_dot_installed()
{
    return electron_dot() != nil;
}

// Epoch Browser keeps history, so private pages, and addresses with a password in them, stay here.
static bool can_hand_off(WebContentView& view, URL::URL const& url)
{
    return view.is_private() == WebView::IsPrivate::No && url.scheme().is_one_of("http"sv, "https"sv) && !url.includes_credentials();
}

void open_in_electron_dot(WebContentView& view, URL::URL const& url)
{
    if (!can_hand_off(view, url))
        return show_dot_notice(view, "Open a regular web page first");
    auto* application = electron_dot();
    if (application == nil)
        return show_dot_notice(view, "Epoch Browser was not found on this Mac");
    QPointer<WebContentView> source(&view);
    [[NSWorkspace sharedWorkspace] openURLs:@[ url_to_ns_url(url) ]
                       withApplicationAtURL:application
                              configuration:[NSWorkspaceOpenConfiguration configuration]
                          completionHandler:^(NSRunningApplication* opened, NSError* error) {
                              if (opened != nil && error == nil)
                                  return;
                              QMetaObject::invokeMethod(qApp, [source] {
                                  if (source)
                                      show_dot_notice(*source, "Epoch Browser did not open");
                              });
                          }];
}

void add_electron_dot_action(QMenu& menu, RemoteView& view, URL::URL const& url)
{
    auto* page = dynamic_cast<WebContentView*>(&view);
    if (!page || !can_hand_off(*page, url) || electron_dot() == nil)
        return;
    QObject::connect(menu.addAction("Open link in Epoch Browser"), &QAction::triggered, &menu, [id = view.view_id(), url] {
        if (auto* page = dynamic_cast<WebContentView*>(RemoteView::find(id)))
            open_in_electron_dot(*page, url);
    });
}

}
