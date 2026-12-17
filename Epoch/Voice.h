/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <Epoch/SpeechBridge.h>

namespace Epoch {

enum class VoiceAvailability {
    Available,
    Unavailable,
};

struct RecognitionCallbacks {
    Function<void(String const& partial)> on_partial;
    Function<void(String const& final_text)> on_final;
    Function<void(bool denied)> on_error;
    // Called once the microphone is recording, after any permission prompts.
    Function<void()> on_ready;
};

class SpeechRecogniser {
    AK_ALLOC_WITH_KMALLOC;

public:
    virtual ~SpeechRecogniser() = default;
    virtual VoiceAvailability availability() const = 0;
    virtual void start(RecognitionCallbacks) = 0;
    virtual void stop() = 0;
    virtual bool is_listening() const = 0;
};

using RecogniserFactory = Function<OwnPtr<SpeechRecogniser>()>;
using VoiceFactory = Function<OwnPtr<Voice>()>;

#if defined(AK_OS_MACOS)
bool voice_recognition_available();
bool voice_speech_available();
OwnPtr<SpeechRecogniser> create_speech_recogniser();
OwnPtr<Voice> create_chat_voice();
void set_recogniser_factory_for_testing(RecogniserFactory);
void set_voice_factory_for_testing(VoiceFactory);
void notify_voice_availability_changed();
#else
inline bool voice_recognition_available() { return false; }
inline bool voice_speech_available() { return false; }
inline OwnPtr<SpeechRecogniser> create_speech_recogniser() { return {}; }
inline OwnPtr<Voice> create_chat_voice() { return {}; }
inline void set_recogniser_factory_for_testing(RecogniserFactory) { }
inline void set_voice_factory_for_testing(VoiceFactory) { }
inline void notify_voice_availability_changed() { }
#endif

}
