/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

namespace Ladybird {

class BrowserWindow;
class WebContentView;

// Offers logins saved in Epoch Browser for the current page's exact origin.
void show_epoch_logins(WebContentView&);
// ⌘\ (Ctrl+\ elsewhere) opens the same menu.
void install_epoch_logins_shortcut(BrowserWindow&);

}
