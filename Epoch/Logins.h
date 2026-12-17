/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>

namespace Ladybird {

class BrowserWindow;
class WebContentView;

// Offers saved logins for the current page's exact origin (Epoch Next's own store
// alongside the optional read-only Epoch Browser link).
void show_epoch_logins(WebContentView&);
// ⌘\ (Ctrl+\ elsewhere) opens the same menu.
void install_epoch_logins_shortcut(BrowserWindow&);
void dismiss_epoch_password_prompts(BrowserWindow&);
void set_password_prompt_timeout_ms_for_testing(Optional<int>);

}
