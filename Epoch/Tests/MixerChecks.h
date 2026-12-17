/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/Timer.h>
#include <math.h>

// Keep registration in the original suite so --suite and discovery agree.
static void check_epoch_tab_volume_starts_quiet_is_independent_of_mute_and_dies_with_the_group()
{
    MixerFixture fixture;
    auto& mixer = *fixture.mixer;
    mixer.set_epoch_volume(OTHER_GROUP, 0);
    mixer.set_group_authorization(OTHER_GROUP, Audio::PlaybackGroupAuthorization::Authorized);
    auto baseline = fixture.add_client(1, 1.0f, AUTHORIZED_GROUP);
    auto changed = fixture.add_client(2, 1.0f, OTHER_GROUP);
    mixer.resume_client(1);
    mixer.resume_client(2);
    auto render = [&](float first, float last) {
        EXPECT_EQ(baseline.try_push(constant_frames(512, 0.125f)), 512u);
        EXPECT_EQ(changed.try_push(constant_frames(512, 0.5f)), 512u);
        auto output = fixture.device->render(512);
        EXPECT_EQ(output.size(), 512u * CHANNEL_COUNT);
        auto previous = first;
        for (size_t i = 0; i < output.size(); i += CHANNEL_COUNT) {
            EXPECT(fabsf(output[i] - previous) < 0.003f);
            for (size_t c = 1; c < CHANNEL_COUNT; ++c)
                EXPECT_EQ(output[i], output[i + c]);
            previous = output[i];
        }
        EXPECT_EQ(previous, last);
    };
    render(0.125f, 0.125f); // No full-volume first packet.
    mixer.set_epoch_volume(OTHER_GROUP, 50);
    render(0.125f, 0.375f);
    mixer.set_group_mute_state(OTHER_GROUP, Audio::PlaybackGroupMuteState::Muted);
    mixer.set_epoch_volume(OTHER_GROUP, 25);
    render(0.125f, 0.125f);
    mixer.set_group_mute_state(OTHER_GROUP, Audio::PlaybackGroupMuteState::Unmuted);
    render(0.25f, 0.25f);
    mixer.set_epoch_volume(OTHER_GROUP, 255);
    render(0.25f, 0.25f);
    mixer.set_epoch_volume(OTHER_GROUP, 100);
    render(0.25f, 0.625f);
    mixer.set_epoch_volume(OTHER_GROUP, 0);
    render(0.625f, 0.125f);
    mixer.set_group_authorization(OTHER_GROUP, Audio::PlaybackGroupAuthorization::Unauthorized);
    mixer.set_group_authorization(OTHER_GROUP, Audio::PlaybackGroupAuthorization::Authorized);
    render(0.625f, 0.625f);
}

static void check_epoch_levels_observe_only_one_unmuted_group_without_changing_the_output()
{
    MixerFixture fixture;
    auto& mixer = *fixture.mixer;
    mixer.set_group_authorization(OTHER_GROUP, Audio::PlaybackGroupAuthorization::Authorized);
    auto low = fixture.add_client(1, 1.0f, AUTHORIZED_GROUP);
    auto high = fixture.add_client(2, 1.0f, OTHER_GROUP);
    Vector<float> first;
    Vector<float> second;
    for (size_t i = 0; i < 512; ++i) {
        for (size_t j = 0; j < CHANNEL_COUNT; ++j) {
            first.append(0.25f * sinf(6.2831853f * static_cast<float>(i) / 128)); // 375 Hz
            second.append(0.5f * sinf(6.2831853f * static_cast<float>(i) / 8)); // 6 kHz
        }
    }
    mixer.resume_client(1);
    mixer.resume_client(2);
    auto render = [&](bool muted = false) {
        EXPECT_EQ(low.try_push(first), 512u);
        EXPECT_EQ(high.try_push(second), 512u);
        auto output = fixture.device->render(512);
        for (size_t i = 0; i < output.size(); ++i)
            EXPECT_EQ(output[i], (muted ? 0.f : first[i]) + second[i]);
    };
    render();
    // Nothing from before attachment, and another session cannot read or stop this one.
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, false).is_empty());
    for (int i = 0; i < 4; ++i)
        render();
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 99, false).is_empty());
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 99, true).is_empty());
    auto levels = mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, false);
    VERIFY(levels.length() == 72);
    EXPECT(levels.bytes()[66] > 196);
    EXPECT(levels.bytes()[69] < 20);
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, false).is_empty());
    render();
    mixer.set_group_mute_state(AUTHORIZED_GROUP, Audio::PlaybackGroupMuteState::Muted);
    render(true);
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, false).is_empty());
    mixer.set_group_mute_state(AUTHORIZED_GROUP, Audio::PlaybackGroupMuteState::Unmuted);
    EXPECT(mixer.epoch_spectrum(OTHER_GROUP, 82, false).is_empty());
    for (int i = 0; i < 4; ++i)
        render();
    auto other = mixer.epoch_spectrum(OTHER_GROUP, 82, false);
    VERIFY(other.length() == 72);
    EXPECT(other.bytes()[69] > 220);
    EXPECT(other.bytes()[66] < 20);
    render();
    mixer.set_group_authorization(OTHER_GROUP, Audio::PlaybackGroupAuthorization::Unauthorized);
    EXPECT(mixer.epoch_spectrum(OTHER_GROUP, 82, false).is_empty());
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, false).is_empty());
    (void)mixer.epoch_spectrum(AUTHORIZED_GROUP, 45, true);
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 86, false).is_empty());
}

static void check_epoch_levels_expire_without_a_new_request()
{
    MixerFixture fixture;
    auto producer = fixture.add_client(1);
    auto& mixer = *fixture.mixer;
    mixer.resume_client(1);
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 18, false).is_empty());
    EXPECT_EQ(producer.try_push(constant_frames(256, 0.1f)), 256u);
    fixture.render_and_report(256);
    // Let the single-shot lease expire before a late request. No stale samples.
    bool done = false;
    auto timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(510), [&] { done = true; });
    timer->start();
    fixture.loop.spin_until([&] { return done; });
    EXPECT(mixer.epoch_spectrum(AUTHORIZED_GROUP, 18, false).is_empty());
}
