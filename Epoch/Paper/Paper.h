/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <Epoch/Epoch.h>

class QByteArray;
class QDialog;
class QString;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void install_epoch_print(BrowserWindow&);
void open_epoch_paper(WebContentView&, bool prefer_print);
bool handle_epoch_paper(u64 page_id, String const& name, JsonValue const& data, Function<bool()> activate, Epoch::PageMessageSender const& send);

namespace Paper {

void preview(WebContentView&, JsonObject plan, bool prefer_print);
QByteArray make_pdf(QDialog&);
#if defined(AK_OS_MACOS)
bool print_pdf(QWidget&, QByteArray const&);
#endif

}

}
