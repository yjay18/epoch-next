/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/SpeechBridge.h>

#import <AVFoundation/AVFoundation.h>

@interface EpochSpeechDelegate : NSObject <AVSpeechSynthesizerDelegate> {
@public
    AVSpeechUtterance* current;
    Function<void(bool)> completion;
}
@end

@implementation EpochSpeechDelegate

- (void)settle:(AVSpeechUtterance*)utterance success:(BOOL)success
{
    // All state lives on the UI thread. A queued notification may arrive after
    // pause, replacement of an utterance, a profile switch or document teardown.
    dispatch_async(dispatch_get_main_queue(), ^{
        if (self->current != utterance || !self->completion)
            return;
        self->current = nil;
        auto done = move(self->completion);
        done(success);
    });
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer didFinishSpeechUtterance:(AVSpeechUtterance*)utterance
{
    [self settle:utterance success:YES];
}

- (void)speechSynthesizer:(AVSpeechSynthesizer*)synthesizer didCancelSpeechUtterance:(AVSpeechUtterance*)utterance
{
    [self settle:utterance success:NO];
}

@end

namespace Epoch {

#ifdef EPOCH_SILENT_SPEECH_TEST
static size_t s_frames;
#endif

class SystemVoice final : public Voice {
public:
    virtual ~SystemVoice() override
    {
        stop();
        m_synth.delegate = nil;
    }

    virtual bool speak(String const& text, u32 rate, Function<void(bool)> done) override
    {
        stop();
        if (!m_synth) {
            m_synth = [[AVSpeechSynthesizer alloc] init];
            m_delegate = [[EpochSpeechDelegate alloc] init];
            m_synth.delegate = m_delegate;
        }
        auto string = [[NSString alloc] initWithBytes:text.bytes().data() length:text.bytes().size() encoding:NSUTF8StringEncoding];
        if (!m_synth || !string.length)
            return false;
        auto utterance = [AVSpeechUtterance speechUtteranceWithString:string];
        utterance.rate = AVSpeechUtteranceDefaultSpeechRate * static_cast<float>(rate) / 100.0f;
        utterance.prefersAssistiveTechnologySettings = NO;
        m_delegate->current = utterance;
        m_delegate->completion = move(done);
#ifdef EPOCH_SILENT_SPEECH_TEST
        // This build cannot send sound to an output device.
        [m_synth writeUtterance:utterance toBufferCallback:^(AVAudioBuffer* buffer) {
            if (![buffer isKindOfClass:AVAudioPCMBuffer.class])
                return;
            auto frames = ((AVAudioPCMBuffer*)buffer).frameLength;
            dispatch_async(dispatch_get_main_queue(), ^{
                s_frames += frames;
            });
        }];
#else
        [m_synth speakUtterance:utterance];
#endif
        return true;
    }

    virtual void stop() override
    {
        if (!m_delegate || !m_delegate->current)
            return;
        m_delegate->current = nil;
        m_delegate->completion = nullptr;
        [m_synth stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
    }

private:
    AVSpeechSynthesizer* m_synth { nil };
    EpochSpeechDelegate* m_delegate { nil };
};

OwnPtr<Voice> system_voice()
{
    return make<SystemVoice>();
}

#ifdef EPOCH_SILENT_SPEECH_TEST
size_t run_silent_speech_test()
{
    @autoreleasepool {
        bool completed = false;
        bool success = false;
        auto voice = system_voice();
        s_frames = 0;
        if (!voice->speak("A quiet afternoon at the coast."_string, 100, [&](bool ok) {
                completed = true;
                success = ok;
            }))
            return 0;
        auto deadline = [NSDate dateWithTimeIntervalSinceNow:20];
        while ((!completed || !s_frames) && deadline.timeIntervalSinceNow > 0)
            [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
        return success ? s_frames : 0;
    }
}
#endif

}
