/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";

{
    const bridge = epoch.scoped("draw");
    const docs = epoch.scoped("docs");
    const unavailable = async () => ({ ok: false });
    window.epochDraw = Object.freeze({
        get: id => bridge.call("get", { id }),
        save: (id, scene, expected, preview) => bridge.call("save", { id, scene, expected, preview }),
        rename: (id, title) => docs.call("drawing-rename", { id, title }),
        draft: (id, what) => bridge.call("draft", { id, what }),
        aiAction: (action, ids) => bridge.call("ai-action", {
            id: new URLSearchParams(location.search).get("id") || "ca11ab1e00000000",
            action,
            ids,
        }),
        preferences: patch => bridge.call("preferences", patch || {}),
        onChatEnabled: listener => window.epoch.on("chat:enabled", listener),
        library: () => bridge.call("library"),
        saveLibrary: list => bridge.call("library-save", { list }),
        copy: data => bridge.call("copy", { data }),
        export: (id, format, extra) => extra.copy ? bridge.call("copy", { data: extra.data })
            : bridge.call("export", { id, format, data: extra.data }),
        boardList: () => bridge.call("list"),
        switchBoard: async id => { location.href = "about:draw?id=" + encodeURIComponent(id); },
        cardSources: () => bridge.call("card-sources"),
        cardAdd: async (kind, ref) => {
            if (kind !== "tab") return bridge.call("card-add", { kind, ref });
            const sources = await bridge.call("card-sources");
            const tab = sources.tabs?.find(source => source.ref === ref);
            return tab ? { ok: true, card: { kind: "link", url: ref, title: tab.title, sub: new URL(ref).host } }
                : { ok: false, message: "That tab is gone" };
        },
        cardOpen: async card => {
            const target = typeof card === "string" ? card
                : card.kind === "note" ? "epoch://docs/" + card.id
                : card.kind === "draw" ? "epoch://draw/" + card.id
                : card.url;
            const internal = /^(?:epoch|dot):\/\/(docs|draw)\/([0-9a-f]{16})(#[0-9a-z]{8})?$/.exec(target);
            if (internal) {
                const [, page, id, hash = ""] = internal;
                if (await window.EpochDraw.flush())
                    location.href = "about:" + (page === "docs" ? "notes" : "draw") + "?id=" + id + hash;
            } else if (/^https?:\/\//i.test(target)) {
                const opened = await docs.call("link", { url: target });
                if (!opened?.ok) window.open(target, "_blank", "noopener");
            }
        },
        imageRead: reference => docs.call("image-read", { reference }),
        imageAdd: (id, bytes) => {
            if (bytes.length > 10 * 1024 * 1024) return unavailable();
            let binary = "";
            for (let offset = 0; offset < bytes.length; offset += 16384)
                binary += String.fromCharCode(...bytes.subarray(offset, offset + 16384));
            return bridge.call("image-add", { id, bytes: btoa(binary) });
        },
        onChange: listener => bridge.on("changed", listener),
    });
}
