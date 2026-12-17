/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AudioServer/ControlConnection.h>
#include <AudioServer/Tabs.h>

namespace AudioServer {

void ControlConnection::epoch_set_volume(u64 tab_id, Audio::PlaybackGroupId group, u8 percent)
{
    if (percent <= 100)
        Tabs::the().set_epoch_volume(tab_id, group, percent);
}

void ControlConnection::epoch_request_spectrum(u64 tab_id, Audio::PlaybackGroupId group, u64 session, u64 request_id, bool stop)
{
    auto levels = Tabs::the().epoch_spectrum(tab_id, group, session, stop);
    if (!stop)
        async_epoch_spectrum(session, request_id, move(levels));
}

}
