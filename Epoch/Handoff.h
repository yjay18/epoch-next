/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibURL/Forward.h>

class QMenu;

namespace Ladybird {
class RemoteView;
class WebContentView;

bool electron_epoch_installed();
void open_in_electron_epoch(WebContentView&, URL::URL const&);
void add_electron_epoch_action(QMenu&, RemoteView&, URL::URL const&);
}
