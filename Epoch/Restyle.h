/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>

namespace Ladybird {

class Tab;
class WebContentView;

struct RestyleSiteState {
    bool visible { false };
    bool enabled { false };
    String origin;
};

void install_epoch_restyle();
void shutdown_epoch_restyle();
void sync_epoch_restyle(Tab&);
void clear_epoch_restyle_for_view(WebContentView&);

RestyleSiteState epoch_restyle_site_state(Tab const&);
void set_epoch_restyle_enabled(Tab&, String const& origin, bool enabled);
void remove_epoch_restyle(Tab&, String const& origin);

}
