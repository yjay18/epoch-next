/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/OwnPtr.h>
#include <Epoch/Epoch.h>

namespace Epoch {

// A voice delivers one completion on the UI thread. stop() invalidates the callback
// synchronously, including any completion that has already been queued.
class Voice {
    AK_ALLOC_WITH_KMALLOC;

public:
    virtual ~Voice() = default;
    virtual bool speak(String const&, u32 rate, Function<void(bool)> done) = 0;
    virtual void stop() = 0;
};

#if defined(AK_OS_MACOS)
OwnPtr<Voice> system_voice();
#    ifdef EPOCH_SILENT_SPEECH_TEST
size_t run_silent_speech_test();
#    endif
#else
inline OwnPtr<Voice> system_voice() { return {}; }
#endif

class SpeechBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    SpeechBridge(u64 owner, bool is_private, OwnPtr<Voice>, Function<bool()> activate, PageMessageSender);
    ~SpeechBridge();
    void receive(StringView, JsonValue const&);

private:
    void cancel();
    void update(JsonObject);
    void finished(String const& token, bool success);
    JsonObject request(JsonObject);

    u64 m_owner;
    bool m_private;
    OwnPtr<Voice> m_voice;
    Function<bool()> m_activate;
    PageMessageSender m_send;
    u64 m_registration { 0 };
    String m_id;
    String m_token;
};

}
