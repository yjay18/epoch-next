/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/Noncopyable.h>
#include <AK/OwnPtr.h>
#include <AK/String.h>
#include <AK/kmalloc.h>

namespace Ladybird {

class BrowserWindow;
class Tab;

class ChatAgent {
    AK_MAKE_NONCOPYABLE(ChatAgent);

public:
    AK_ALLOC_WITH_KMALLOC;
    struct Impl;

    struct Host {
        Function<BrowserWindow*()> window;
        Function<void(String step, JsonObject result)> action_done;
        Function<void(u64 view, String kind, String url, String title)> tab_event;
        Function<void(StringView reason)> pause;
        Function<void()> stop;
    };

    explicit ChatAgent(Host);
    ~ChatAgent();

    static void pause_all(StringView reason);
    static bool any_active();

    void execute(String step, String kind, JsonObject action);
    void release_views(Vector<u64> const& views);
    void release_all();
    void cancel_pending();

private:
    OwnPtr<Impl> m_impl;
};

}
