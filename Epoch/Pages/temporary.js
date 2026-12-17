/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";
// Only the native instance can confirm how this browsing session was made.
epoch.invoke("temporary:status").then(isolated => {
    if (isolated !== true) {
        document.title = "Open a temporary window";
        return;
    }
    document.getElementById("idle").hidden = true;
    document.getElementById("isolated").hidden = false;
    document.title = "Temporary window";
}).catch(() => {});
