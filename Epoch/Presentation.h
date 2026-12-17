/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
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

void toggle_epoch_presentation(BrowserWindow&);
void cover_epoch_presentation(TabWidget&);
void epoch_sensitive_input(WebContentView&);
bool epoch_presenting(QWidget const&);

void epoch_show_notification(WebView::NotificationBackend&, WebView::PlatformNotification);
void epoch_close_notification(WebView::NotificationBackend&, u64 id);
void epoch_finish_presentation(String const&, WebView::NotificationBackend* = nullptr);

}
