/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/Forward.h>

class QWidget;

namespace WebView {

class NotificationBackend;
struct PlatformNotification;

}

namespace Ladybird {

class BrowserWindow;
class TabWidget;
class WebContentView;

void toggle_dot_presentation(BrowserWindow&);
void cover_dot_presentation(TabWidget&);
void dot_sensitive_input(WebContentView&);
bool dot_presenting(QWidget const&);

void dot_show_notification(WebView::NotificationBackend&, WebView::PlatformNotification);
void dot_close_notification(WebView::NotificationBackend&, u64 id);
void dot_finish_presentation(String const&, WebView::NotificationBackend* = nullptr);

}
