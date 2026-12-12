/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <AK/JsonObject.h>
#include <Dot/Dot.h>

class QByteArray;
class QDialog;
class QString;
class QWidget;

namespace Ladybird {

class BrowserWindow;
class WebContentView;

void install_dot_print(BrowserWindow&);
void open_dot_paper(WebContentView&, bool prefer_print);
bool handle_dot_paper(u64 page_id, String const& name, JsonValue const& data, Function<bool()> activate, Dot::PageMessageSender const& send);

namespace Paper {

void preview(WebContentView&, JsonObject plan, bool prefer_print);
QByteArray make_pdf(QDialog&);
#if defined(AK_OS_MACOS)
bool print_pdf(QWidget&, QByteArray const&);
#endif

}

}
