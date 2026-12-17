/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/NeverDestroyed.h>
#include <Epoch/Epoch.h>
#include <Epoch/Voice.h>

#include <QGuiApplication>
#include <memory>

#import <AVFoundation/AVFoundation.h>
#import <Speech/Speech.h>

namespace Epoch {

namespace {

bool is_offscreen_test()
{
    return QGuiApplication::platformName() == QStringLiteral("offscreen");
}

RecogniserFactory& test_recogniser_factory()
{
    static NeverDestroyed<RecogniserFactory> factory;
    return *factory;
}

VoiceFactory& test_voice_factory()
{
    static NeverDestroyed<VoiceFactory> factory;
    return *factory;
}

String string_from_nsstring(NSString* value)
{
    if (!value || !value.length)
        return {};
    char const* utf8 = value.UTF8String;
    if (!utf8)
        return {};
    return String::from_utf8_with_replacement_character({ utf8, strlen(utf8) });
}

bool has_on_device_recogniser()
{
    auto speech_status = [SFSpeechRecognizer authorizationStatus];
    if (speech_status == SFSpeechRecognizerAuthorizationStatusDenied || speech_status == SFSpeechRecognizerAuthorizationStatusRestricted)
        return false;
    auto mic_status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
    if (mic_status == AVAuthorizationStatusDenied || mic_status == AVAuthorizationStatusRestricted)
        return false;
    @autoreleasepool {
        SFSpeechRecognizer* recogniser = [[SFSpeechRecognizer alloc] init];
        return recogniser && recogniser.isAvailable && recogniser.supportsOnDeviceRecognition;
    }
}

class OnDeviceSpeechRecogniser final : public SpeechRecogniser {
public:
    struct SharedState {
        bool alive { true };
        u64 session_id { 0 };
        bool listening { false };
        RecognitionCallbacks callbacks;
        SFSpeechRecognizer* recogniser { nil };
        SFSpeechAudioBufferRecognitionRequest* request { nil };
        SFSpeechRecognitionTask* task { nil };
        AVAudioEngine* engine { nil };
        bool tap_installed { false };
    };

    OnDeviceSpeechRecogniser()
        : m_state(std::make_shared<SharedState>())
    {
    }

    virtual ~OnDeviceSpeechRecogniser() override
    {
        stop();
        m_state->alive = false;
    }

    virtual VoiceAvailability availability() const override
    {
        return has_on_device_recogniser() ? VoiceAvailability::Available : VoiceAvailability::Unavailable;
    }

    virtual bool is_listening() const override
    {
        return m_state->listening;
    }

    virtual void start(RecognitionCallbacks callbacks) override
    {
        stop();
        u64 session = ++m_state->session_id;
        m_state->listening = true;
        m_state->callbacks = move(callbacks);
        request_speech_permission(m_state, session);
    }

    virtual void stop() override
    {
        ++m_state->session_id;
        m_state->listening = false;
        m_state->callbacks = {};
        teardown(*m_state);
    }

private:
    static void teardown(SharedState& state)
    {
        if (state.engine) {
            if (state.tap_installed) {
                [state.engine.inputNode removeTapOnBus:0];
                state.tap_installed = false;
            }
            if (state.engine.isRunning)
                [state.engine stop];
            state.engine = nil;
        }
        if (state.request) {
            [state.request endAudio];
            state.request = nil;
        }
        if (state.task) {
            [state.task cancel];
            state.task = nil;
        }
        state.recogniser = nil;
    }

    static void fail(std::shared_ptr<SharedState> const& state, u64 session, bool denied)
    {
        if (!state->alive || state->session_id != session || !state->listening)
            return;
        auto cb = move(state->callbacks.on_error);
        state->listening = false;
        state->callbacks = {};
        teardown(*state);
        if (denied)
            notify_voice_availability_changed();
        if (cb)
            cb(denied);
    }

    static void request_speech_permission(std::shared_ptr<SharedState> state, u64 session)
    {
        auto status = [SFSpeechRecognizer authorizationStatus];
        if (status == SFSpeechRecognizerAuthorizationStatusDenied || status == SFSpeechRecognizerAuthorizationStatusRestricted) {
            fail(state, session, true);
            return;
        }
        if (status == SFSpeechRecognizerAuthorizationStatusNotDetermined) {
            [SFSpeechRecognizer requestAuthorization:^(SFSpeechRecognizerAuthorizationStatus next_status) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    if (!state->alive || state->session_id != session || !state->listening)
                        return;
                    if (next_status != SFSpeechRecognizerAuthorizationStatusAuthorized) {
                        fail(state, session, true);
                        return;
                    }
                    request_microphone_permission(state, session);
                });
            }];
            return;
        }
        request_microphone_permission(state, session);
    }

    static void request_microphone_permission(std::shared_ptr<SharedState> state, u64 session)
    {
        auto status = [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio];
        if (status == AVAuthorizationStatusDenied || status == AVAuthorizationStatusRestricted) {
            fail(state, session, true);
            return;
        }
        if (status == AVAuthorizationStatusNotDetermined) {
            [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                                     completionHandler:^(BOOL granted) {
                                         dispatch_async(dispatch_get_main_queue(), ^{
                                             if (!state->alive || state->session_id != session || !state->listening)
                                                 return;
                                             if (!granted) {
                                                 fail(state, session, true);
                                                 return;
                                             }
                                             begin_recognition(state, session);
                                         });
                                     }];
            return;
        }
        begin_recognition(state, session);
    }

    static void begin_recognition(std::shared_ptr<SharedState> state, u64 session)
    {
        if (!state->alive || state->session_id != session || !state->listening)
            return;
        @autoreleasepool {
            SFSpeechRecognizer* recogniser = [[SFSpeechRecognizer alloc] init];
            // Never fall back to server-based recognition.
            if (!recogniser || !recogniser.isAvailable || !recogniser.supportsOnDeviceRecognition) {
                fail(state, session, false);
                return;
            }
            SFSpeechAudioBufferRecognitionRequest* request = [[SFSpeechAudioBufferRecognitionRequest alloc] init];
            request.requiresOnDeviceRecognition = YES;
            request.shouldReportPartialResults = YES;
            if (@available(macOS 13, *))
                request.addsPunctuation = YES;

            AVAudioEngine* engine = [[AVAudioEngine alloc] init];
            AVAudioInputNode* input = engine.inputNode;
            AVAudioFormat* format = [input outputFormatForBus:0];
            if (!format || format.channelCount == 0) {
                fail(state, session, false);
                return;
            }

            state->recogniser = recogniser;
            state->request = request;
            state->engine = engine;
            [input installTapOnBus:0
                        bufferSize:1024
                            format:format
                             block:^(AVAudioPCMBuffer* buffer, AVAudioTime*) {
                                 [request appendAudioPCMBuffer:buffer];
                             }];
            state->tap_installed = true;
            [engine prepare];
            NSError* audio_error = nil;
            if (![engine startAndReturnError:&audio_error] || audio_error) {
                fail(state, session, false);
                return;
            }

            state->task = [recogniser recognitionTaskWithRequest:request
                                                   resultHandler:^(SFSpeechRecognitionResult* result, NSError* error) {
                                                       NSString* transcript = result ? [result.bestTranscription.formattedString copy] : nil;
                                                       BOOL is_final = result && result.isFinal;
                                                       BOOL has_error = error != nil;
                                                       dispatch_async(dispatch_get_main_queue(), ^{
                                                           if (!state->alive || state->session_id != session || !state->listening)
                                                               return;
                                                           if (transcript) {
                                                               auto text = string_from_nsstring(transcript);
                                                               if (is_final) {
                                                                   auto cb = move(state->callbacks.on_final);
                                                                   state->listening = false;
                                                                   state->callbacks = {};
                                                                   teardown(*state);
                                                                   if (cb)
                                                                       cb(text);
                                                                   return;
                                                               }
                                                               if (state->callbacks.on_partial)
                                                                   state->callbacks.on_partial(text);
                                                           } else if (is_final) {
                                                               auto cb = move(state->callbacks.on_final);
                                                               state->listening = false;
                                                               state->callbacks = {};
                                                               teardown(*state);
                                                               if (cb)
                                                                   cb({});
                                                               return;
                                                           }
                                                           if (has_error)
                                                               fail(state, session, false);
                                                       });
                                                   }];
            if (!state->task) {
                fail(state, session, false);
                return;
            }
            if (auto ready = move(state->callbacks.on_ready); ready)
                ready();
        }
    }

    std::shared_ptr<SharedState> m_state;
};

}

bool voice_recognition_available()
{
    if (is_offscreen_test()) {
        if (!test_recogniser_factory())
            return false;
        auto recogniser = test_recogniser_factory()();
        return recogniser && recogniser->availability() == VoiceAvailability::Available;
    }
    return has_on_device_recogniser();
}

bool voice_speech_available()
{
    if (is_offscreen_test())
        return static_cast<bool>(test_voice_factory());
    return true;
}

OwnPtr<SpeechRecogniser> create_speech_recogniser()
{
    if (is_offscreen_test()) {
        if (!test_recogniser_factory())
            return {};
        return test_recogniser_factory()();
    }
    if (!has_on_device_recogniser())
        return {};
    return make<OnDeviceSpeechRecogniser>();
}

OwnPtr<Voice> create_chat_voice()
{
    if (is_offscreen_test()) {
        if (!test_voice_factory())
            return {};
        return test_voice_factory()();
    }
    return system_voice();
}

void set_recogniser_factory_for_testing(RecogniserFactory factory)
{
    if (!is_offscreen_test())
        return;
    test_recogniser_factory() = move(factory);
}

void set_voice_factory_for_testing(VoiceFactory factory)
{
    if (!is_offscreen_test())
        return;
    test_voice_factory() = move(factory);
}

void notify_voice_availability_changed()
{
    JsonObject data;
    data.set("voiceAvailable"sv, voice_recognition_available());
    data.set("speechAvailable"sv, voice_speech_available());
    broadcast_event("chat:voiceAvailability"sv, move(data));
}

}
