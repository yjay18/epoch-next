/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/Inspector/Read.h>
#include <QApplication>
#include <QImage>
#include <QPointer>
#include <QTimer>
#include <memory>

#import <Vision/Vision.h>

namespace Ladybird::TextLens {

// Vision runs off the UI thread on a copy of the owner's rectangle. The
// text callback is always delivered on Qt's main event loop.
Function<void()> scan(QImage const& image, ReadCallback completion)
{
    auto* job = [[VNRecognizeTextRequest alloc] init];
    job.recognitionLevel = VNRequestTextRecognitionLevelAccurate;
    job.usesLanguageCorrection = YES;
    if (@available(macOS 13, *))
        job.automaticallyDetectsLanguage = YES;
    auto complete = std::make_shared<ReadCallback>(AK::move(completion));
    auto width = image.width();
    auto height = image.height();
    auto frame = image.toCGImage();
    if (!frame) {
        QTimer::singleShot(0, qApp, [complete] { (*complete)({}, false, false); });
        return {};
    }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        @autoreleasepool {
            VNImageRequestHandler* handler = [[VNImageRequestHandler alloc] initWithCGImage:frame options:@ {}];
            CGImageRelease(frame);
            NSError* error = nil;
            auto success = [handler performRequests:@[ job ] error:&error] && !error;
            auto found = std::make_shared<JsonArray>();
            bool partial = false;
            if (success) {
                size_t bytes = 0;
                for (VNRecognizedTextObservation* line in job.results) {
                    VNRecognizedText* top = [line topCandidates:1].firstObject;
                    if (!top)
                        continue;
                    auto* value = top.string.UTF8String;
                    if (!value)
                        continue;
                    StringView raw { value, strlen(value) };
                    if (found->size() >= 256 || raw.length() > 4096 || (bytes += raw.length()) > 64 * KiB) {
                        partial = true;
                        break;
                    }
                    auto box = line.boundingBox;
                    auto x = qBound(0., CGRectGetMinX(box), 1.) * width;
                    auto y = qBound(0., 1. - CGRectGetMaxY(box), 1.) * height;
                    auto w = qBound(0., CGRectGetMaxX(box), 1.) * width - x;
                    auto h = qBound(0., 1. - CGRectGetMinY(box), 1.) * height - y;
                    if (w < 1 || h < 1)
                        continue;
                    JsonArray bounds;
                    for (auto n : { x, y, w, h })
                        bounds.must_append(n);
                    JsonObject part;
                    part.set("text"sv, MUST(String::from_utf8(raw)));
                    part.set("confidence"sv, static_cast<double>(top.confidence));
                    part.set("rect"sv, AK::move(bounds));
                    found->must_append(AK::move(part));
                }
            }
            if (auto* app = QCoreApplication::instance())
                QMetaObject::invokeMethod(app, [complete, found, partial, success] { (*complete)(AK::move(*found), partial, success); }, Qt::QueuedConnection);
        }
    });
    return [job] { [job cancel]; };
}

}
