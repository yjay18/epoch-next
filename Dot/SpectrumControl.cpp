/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#include <AudioServer/ControlConnection.h>
#include <AudioServer/Tabs.h>

namespace AudioServer {

void ControlConnection::dot_set_volume(u64 tab_id, Audio::PlaybackGroupId group, u8 percent)
{
    if (percent <= 100)
        Tabs::the().set_dot_volume(tab_id, group, percent);
}

void ControlConnection::dot_request_spectrum(u64 tab_id, Audio::PlaybackGroupId group, u64 session, u64 request_id, bool stop)
{
    auto levels = Tabs::the().dot_spectrum(tab_id, group, session, stop);
    if (!stop)
        async_dot_spectrum(session, request_id, move(levels));
}

}
