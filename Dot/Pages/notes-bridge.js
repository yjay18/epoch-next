"use strict";

{
    const bridge = window.dot.scoped("docs");
    const stub = async () => ({ ok: false });
    window.dotDocs = Object.freeze({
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
        lock: async () => ({ ok: true }),
        undo: stub,
        save: stub,
        meetings: stub,
        open: stub,
        link: stub,
        dismissSuggestion: stub,
    });
}
