/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <Epoch/Epoch.h>

namespace Epoch {

class LooksBridge {
    AK_ALLOC_WITH_KMALLOC;

public:
    LooksBridge(bool is_private, Function<bool()> activate, PageMessageSender, Function<void()> refresh);
    ~LooksBridge();
    void receive(StringView, JsonValue const&);

private:
    bool m_private;
    bool m_writing { false };
    Function<bool()> m_activate;
    PageMessageSender m_send;
    Function<void()> m_refresh;
    u64 m_token { 0 };
};

}
