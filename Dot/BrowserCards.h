/*
 * Copyright (c) 2026-present, the Dot developers.
 */
#pragma once

#include <Dot/DashboardBridge.h>

namespace Ladybird {
class BrowserWindow;
class Tab;

namespace BrowserCards {

Dot::DashboardBridge::BrowserSource for_page(u64, Dot::PageMessageSender);
JsonObject read(BrowserWindow&, StringView kind, Optional<String> const& key = {});
void visits_changed();
void tabs_changed(Tab&);

}
}
