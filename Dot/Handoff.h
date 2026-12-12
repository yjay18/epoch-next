/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <LibURL/Forward.h>

class QMenu;

namespace Ladybird {
class RemoteView;
class WebContentView;

bool electron_dot_installed();
void open_in_electron_dot(WebContentView&, URL::URL const&);
void add_electron_dot_action(QMenu&, RemoteView&, URL::URL const&);
}
