/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <AudioServer/AudioServerControlClientEndpoint.h>
#include <AudioServer/AudioServerControlEndpoint.h>
#include <LibIPC/ConnectionToServer.h>
#include <LibWebView/Export.h>

namespace WebView {

// The control plane of a renderer's AudioServer, spoken only by the Browser, which launched it.
class WEBVIEW_API AudioServerControlClient final
    : public IPC::ConnectionToServer<AudioServerControlClientEndpoint, AudioServerControlEndpoint>
    , public AudioServerControlClientEndpoint {
    C_OBJECT_ABSTRACT(AudioServerControlClient);

public:
    explicit AudioServerControlClient(NonnullOwnPtr<IPC::Transport>);
    virtual ~AudioServerControlClient() override;

    // A client of the tab asks to capture from the device for a page; the holder answers with capture_decided.
    Function<void(u64 tab_id, u64 request_id, ByteString const& device_id, Audio::PlaybackGroupId)> on_capture_requested;
    Function<void(u64 tab_id, Audio::PlaybackGroupId, Audio::Audibility)> on_playback_group_audibility_changed;
    Function<void(u64 tab_id, Audio::PlaybackGroupId, bool capturing)> on_capture_activity_changed;
    // Whatever the AudioServer heard goes with it.
    Function<void()> on_death;
    void request_epoch_spectrum(u64 tab_id, Audio::PlaybackGroupId, u64 session, bool stop, Function<void(ByteString)>);

private:
    struct SpectrumRequest {
        u64 id;
        Function<void(ByteString)> callback;
    };
    HashMap<u64, SpectrumRequest> m_epoch_requests;
    u64 m_next_epoch_request { 1 };
    virtual void epoch_spectrum(u64 session, u64 request_id, ByteString levels) override;
    virtual void die() override;
    virtual void capture_requested(u64 tab_id, u64 request_id, ByteString device_id, Audio::PlaybackGroupId group) override;
    virtual void playback_group_audibility_changed(u64 tab_id, Audio::PlaybackGroupId group, Audio::Audibility audibility) override;
    virtual void capture_activity_changed(u64 tab_id, Audio::PlaybackGroupId group, bool capturing) override;
};

}
