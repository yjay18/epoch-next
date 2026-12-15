/*
 * Copyright (c) 2026-present, the Dot developers.
 */
(() => {
    "use strict";
    if (globalThis.dot && typeof globalThis.dot.invoke === "function") return;

    let nextId = 1;
    let loaded = typeof globalThis.ladybird?.sendMessage === "function";
    const pending = new Map();
    const queue = [];
    const listeners = new Map();

    function sendNow(payload) {
        try {
            globalThis.ladybird.sendMessage("dot:call", payload);
        } catch (error) {
            const entry = pending.get(payload.id);
            pending.delete(payload.id);
            entry?.reject(error);
        }
    }

    function send(payload) {
        if (loaded && typeof globalThis.ladybird?.sendMessage === "function") {
            sendNow(payload);
        } else {
            queue.push(payload);
        }
    }

    function flush() {
        loaded = true;
        if (typeof globalThis.ladybird?.sendMessage !== "function") return;
        while (queue.length > 0) {
            sendNow(queue.shift());
        }
    }

    document.addEventListener("WebUILoaded", flush);

    // The native frame sends opaque, contrast-adjusted colors to its own
    // application documents. A look cannot supply property names or CSS.
    let style;
    function paintAppearance(colors) {
        const root = document.documentElement;
        const keys = ["bg","panel","field","fg","muted","soft","line","edge","hover","active","disabled","link","fill","warn","mark","accent","jade","iris","sea"];
        if (!colors) {
            delete root.dataset.dotLook;
            delete root.dataset.dotScheme;
            for (const key of keys) root.style.removeProperty("--dot-" + key);
            return;
        }
        if (typeof colors.dark !== "boolean" || !keys.every(key => typeof colors[key] === "string" && /^#[a-f0-9]{6}$/i.test(colors[key]))) return;
        if (!style) {
            style = document.createElement("link");
            style.rel = "stylesheet";
            style.href = "resource://ladybird/about-pages/appearance.css";
            document.head.append(style);
        }
        for (const key of keys) root.style.setProperty("--dot-" + key, colors[key]);
        root.dataset.dotLook = location.pathname;
        root.dataset.dotScheme = colors.dark ? "dark" : "light";
    }

    document.addEventListener("WebUIMessage", event => {
        const detail = event.detail;
        if (!detail || typeof detail !== "object") return;
        const { name, data } = detail;
        if (name === "dot:appearance") return paintAppearance(data);

        if (name === "dot:reply" && data && typeof data === "object") {
            const entry = pending.get(data.id);
            if (!entry) return;
            pending.delete(data.id);
            if (data.ok) {
                entry.resolve(data.result);
            } else {
                const message = typeof data.error === "string" && data.error.length > 0
                    ? data.error
                    : "Epoch Next bridge call failed";
                entry.reject(new Error(message));
            }
            return;
        }

        if (name === "dot:event" && data && typeof data === "object" && typeof data.event === "string") {
            const set = listeners.get(data.event);
            if (!set || set.size === 0) return;
            for (const fn of [...set]) {
                try {
                    fn(data.data);
                } catch (err) {
                    console.error(err);
                }
            }
        }
    });

    function invoke(method, data = null) {
        if (typeof method !== "string" || method.length === 0) {
            return Promise.reject(new TypeError("Method name must be a non-empty string"));
        }
        const id = nextId++;
        return new Promise((resolve, reject) => {
            // sendMessage clones like WebDriver, which turns undefined fields into null; JSON drops them, as Electron's saves did.
            const body = data === undefined ? null : JSON.parse(JSON.stringify(data));
            pending.set(id, { resolve, reject });
            send({ id, method, data: body });
        });
    }

    function on(event, listener) {
        if (typeof event !== "string" || typeof listener !== "function") {
            throw new TypeError("Event name and listener function are required");
        }
        let set = listeners.get(event);
        if (!set) {
            set = new Set();
            listeners.set(event, set);
        }
        set.add(listener);
        return () => {
            set.delete(listener);
            if (set.size === 0) listeners.delete(event);
        };
    }

    function scoped(prefix) {
        const head = `${prefix}:`;
        return Object.freeze({
            call(name, data = null) {
                return invoke(head + name, data);
            },
            on(event, listener) {
                return on(head + event, listener);
            },
        });
    }

    globalThis.dot = Object.freeze({ invoke, on, scoped });
})();
