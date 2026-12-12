/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/LabBridge.h>

namespace Dot {

class DashboardBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    using WatchAction = Function<bool(StringView, JsonObject const&)>;
    DashboardBridge(bool is_private, Function<bool()> activate, PageMessageSender, WatchAction = {});
    ~DashboardBridge();
    void receive(StringView, JsonValue const&);

private:
    bool m_private;
    Function<bool()> m_activate;
    PageMessageSender m_send;
    WatchAction m_watch;
    u64 m_token { 0 };
    LabJobs m_jobs;
};

}
