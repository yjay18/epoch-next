/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */
#pragma once

#include <Epoch/DashboardBridge.h>

namespace Ladybird {
class BrowserWindow;
class Tab;

namespace BrowserCards {

Epoch::DashboardBridge::BrowserSource for_page(u64, Epoch::PageMessageSender);
JsonObject read(BrowserWindow&, StringView kind, Optional<String> const& key = {});
void visits_changed();
void tabs_changed(Tab&);

}
}
