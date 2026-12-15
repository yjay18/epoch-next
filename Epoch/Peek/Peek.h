/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <LibWebCommon/HTML/PreparedNavigationDescriptor.h>

class QMenu;

namespace Ladybird {

class RemoteView;

namespace Peek {
void add_menu(QMenu&, RemoteView&, Web::HTML::PreparedNavigationDescriptor const&);
}

}
