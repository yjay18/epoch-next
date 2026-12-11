/*
 * Copyright (c) 2026-present, the Dot developers.
 */

#pragma once

#include <Dot/Dot.h>

namespace Dot {

class DashboardBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    DashboardBridge(bool is_private, Function<bool()> activate, PageMessageSender);
    ~DashboardBridge();
    void receive(StringView, JsonValue const&);

private:
    bool m_private;
    Function<bool()> m_activate;
    PageMessageSender m_send;
    u64 m_token { 0 };
};

}
