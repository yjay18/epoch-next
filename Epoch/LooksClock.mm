/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <Epoch/LooksClock.h>
#include <QObject>
#include <QPointer>

#import <AppKit/AppKit.h>

namespace Epoch {

// A running single-shot timer follows monotonic time. The owner may close
// the lid, travel to another zone or change the system clock meanwhile.
void watch_look_clock(QObject& owner, void (*check)())
{
    auto* center = NSNotificationCenter.defaultCenter;
    auto* workspace = NSWorkspace.sharedWorkspace.notificationCenter;
    auto* queue = NSOperationQueue.mainQueue;
    QPointer<QObject> alive(&owner);
    auto notify = ^(NSNotification*) {
        if (alive)
            check();
    };
    auto clock = [center addObserverForName:NSSystemClockDidChangeNotification object:nil queue:queue usingBlock:notify];
    auto zone = [center addObserverForName:NSSystemTimeZoneDidChangeNotification object:nil queue:queue usingBlock:notify];
    auto wake = [workspace addObserverForName:NSWorkspaceDidWakeNotification object:nil queue:queue usingBlock:notify];
    QObject::connect(&owner, &QObject::destroyed, [center, workspace, clock, zone, wake] {
        [center removeObserver:clock];
        [center removeObserver:zone];
        [workspace removeObserver:wake];
    });
}

}
