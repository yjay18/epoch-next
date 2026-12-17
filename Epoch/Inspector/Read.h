/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <QImage>
#include <QRect>

class QMenu;
namespace WebView {
struct ContextMenuRequest;
}

namespace Ladybird {

class WebContentView;

namespace TextLens {

void add_menu(QMenu&, WebView::ContextMenuRequest const&);
void begin(WebContentView&);
void overlay(WebContentView&, JsonObject source, QRect selection);
void recognize(WebContentView&, JsonObject source, QImage);
void review(WebContentView&, JsonObject source, QImage);
void cancel(WebContentView&);

using ReadCallback = Function<void(JsonArray, bool partial, bool success)>;
Function<void()> scan(QImage const&, ReadCallback);

}
}
