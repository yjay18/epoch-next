/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AudioServer/PlaybackStreamMixer.h>
#include <LibCore/Timer.h>

namespace Audio {

void PlaybackStreamMixer::set_epoch_volume(PlaybackGroupId group, u8 percent)
{
    if (percent > 100)
        return;
    MutexLocker locker(m_state->m_mutex);
    auto& mix = m_state->m_group_mixes.ensure(group);
    mix.gain.set(percent, mix.has_samples && !m_state->m_muted_groups.contains(group));
}

ByteString PlaybackStreamMixer::epoch_spectrum(PlaybackGroupId group, u64 session, bool stop)
{
    if (!session)
        return {};
    Optional<Epoch::PlaybackWindow> snapshot;
    u32 rate = 0;
    {
        MutexLocker locker(m_state->m_mutex);
        auto& probe = m_state->m_epoch_probe;
        if (probe && (probe->session != session || probe->group != group))
            return {};
        if (stop || !m_state->m_authorized_groups.contains(group) || m_state->m_muted_groups.contains(group)
            || m_state->m_device_is_unusable || !m_state->m_sample_rate) {
            probe.clear();
            return {};
        }
        if (!probe) {
            probe = make<MixState::PlaybackProbe>();
            probe->group = group;
            probe->session = session;
        }
        if (probe->fresh) {
            snapshot = probe->window;
            rate = m_state->m_sample_rate;
            probe->fresh = false;
        }
    }

    // A renderer or UI process can disappear without detaching. Leave no
    // permanent subscription behind, even if playback itself continues.
    if (!m_epoch_expiry) {
        m_epoch_expiry = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(400), [this] {
            MutexLocker locker(m_state->m_mutex);
            m_state->m_epoch_probe.clear();
        });
    }
    m_epoch_expiry->restart();
    return snapshot.has_value() ? snapshot->levels(rate) : ByteString {};
}

}
