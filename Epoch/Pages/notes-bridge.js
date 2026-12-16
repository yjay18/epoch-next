/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";

{
    const bridge = window.epoch.scoped("docs");
    const stub = async () => ({ ok: false });
    const openDrawing = id => bridge.call("drawing-open", { id });
    window.epochDocs = Object.freeze({
        workspace: () => bridge.call("workspace"),
        list: (query = "") => bridge.call("list", { query }),
        get: id => bridge.call("get", { id }),
        create: data => bridge.call("create", data),
        update: data => bridge.call("update", data),
        restore: (id, index, expected) => bridge.call("restore", { id, index, expected }),
        remove: (id, expected) => bridge.call("delete", { id, expected }),
        preferences: data => bridge.call("preferences", data),
        folderCreate: data => bridge.call("folder-create", data),
        folderUpdate: data => bridge.call("folder-update", data),
        folderDelete: id => bridge.call("folder-delete", { id }),
        move: data => bridge.call("move", data),
        reorder: data => bridge.call("reorder", data),
        copy: (id, markdown) => bridge.call("copy", { id, markdown }),
        onChange: listener => bridge.on("changed", listener),
        onSuggestionResult: () => () => {},
        lock: (id, locked) => bridge.call("lock", { id, locked }),
        undo: id => bridge.call("trash-restore", { id }),
        pin: (id, pinned) => bridge.call("pin", { id, pinned }),
        tags: () => bridge.call("tags"),
        linkedFrom: id => bridge.call("linked-from", { id }),
        trash: () => bridge.call("trash"),
        trashRestore: id => bridge.call("trash-restore", { id }),
        hardDelete: id => bridge.call("hard-delete", { id, confirmed: true }),
        emptyTrash: () => bridge.call("empty-trash", { confirmed: true }),
        templates: () => bridge.call("templates"),
        templateSave: (id, title) => bridge.call("template-save", { id, title }),
        templateRename: (id, title) => bridge.call("template-rename", { id, title }),
        templateDelete: id => bridge.call("template-delete", { id, confirmed: true }),
        templateCreate: (id, folderId) => bridge.call("template-create", { id, folderId }),
        export: data => bridge.call("export", data),
        imageAdd: (id, bytes) => {
            if (bytes.length > 10 * 1024 * 1024) return stub();
            let binary = "";
            for (let offset = 0; offset < bytes.length; offset += 16384)
                binary += String.fromCharCode(...bytes.subarray(offset, offset + 16384));
            return bridge.call("image-add", { id, bytes: btoa(binary) });
        },
        imageRead: reference => bridge.call("image-read", { reference }),
        drawingCreate: () => bridge.call("drawing-create"),
        drawingRead: id => bridge.call("drawing-read", { id }),
        drawingOpen: openDrawing,
        drawingNew: () => openDrawing("ca11ab1e00000000"),
        save: stub,
        meetings: stub,
        open: id => bridge.call("open", id ? { id } : {}),
        link: url => bridge.call("link", { url }),
        dismissSuggestion: stub,
    });
}
