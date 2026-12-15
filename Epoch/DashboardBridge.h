/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 */

#pragma once

#include <Epoch/LabBridge.h>

namespace Epoch {

class DashboardBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    using NativeAction = Function<bool(StringView, JsonObject const&)>;
    using BrowserSource = Function<JsonObject(StringView kind, Optional<String> const& key)>;
    DashboardBridge(bool is_private, Function<bool()> activate, PageMessageSender, NativeAction = {}, BrowserSource = {});
    ~DashboardBridge();
    void receive(StringView, JsonValue const&);

private:
    bool m_private;
    Function<bool()> m_activate;
    PageMessageSender m_send;
    NativeAction m_action;
    BrowserSource m_source;
    u64 m_token { 0 };
    LabJobs m_jobs;
};

}
