/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibURL/Forward.h>

class QMenu;

namespace Ladybird {
class RemoteView;
class WebContentView;

#if defined(AK_OS_MACOS)
bool electron_epoch_installed();
void open_in_electron_epoch(WebContentView&, URL::URL const&);
void add_electron_epoch_action(QMenu&, RemoteView&, URL::URL const&);
#else
inline bool electron_epoch_installed() { return false; }
inline void open_in_electron_epoch(WebContentView&, URL::URL const&) { }
inline void add_electron_epoch_action(QMenu&, RemoteView&, URL::URL const&) { }
#endif
}
