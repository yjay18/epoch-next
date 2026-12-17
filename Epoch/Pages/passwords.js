/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const api = globalThis.epoch.scoped("passwords");
    const $ = id => document.getElementById(id);

    const searchWrap = $("searchWrap");
    const queryInput = $("query");
    const statusLine = $("status");
    const startOver = $("startOver");
    const savedSection = $("savedSection");
    const savedList = $("savedList");
    const neverSection = $("neverSection");
    const neverList = $("neverList");

    let state = { logins: [], never: [] };
    const revealed = new Map();
    let busy = false;
    let confirmingDelete = null;

    function setStatus(text, isError = false) {
        statusLine.textContent = text || "";
        statusLine.classList.toggle("error", Boolean(text && isError));
        statusLine.hidden = !text;
    }

    function clearRevealed() {
        if (revealed.size === 0) return;
        revealed.clear();
        render();
    }

    function matches(entry, needle) {
        if (!needle) return true;
        return [entry.host, entry.origin, entry.username]
            .some(value => typeof value === "string" && value.toLowerCase().includes(needle));
    }

    function makeButton(label, cls, onClick) {
        const button = document.createElement("button");
        button.type = "button";
        if (cls) button.className = cls;
        button.textContent = label;
        button.disabled = busy;
        button.addEventListener("click", onClick);
        return button;
    }

    function render() {
        const needle = queryInput.value.trim().toLowerCase();
        const hasAny = state.logins.length > 0 || state.never.length > 0;
        searchWrap.hidden = !hasAny;

        savedList.textContent = "";
        neverList.textContent = "";

        const logins = state.logins.filter(item => matches(item, needle));
        const never = state.never.filter(item => matches(item, needle));

        savedSection.hidden = logins.length === 0;
        for (const item of logins) {
            const row = document.createElement("div");
            row.className = "row";
            row.dataset.id = item.id;

            const site = document.createElement("div");
            site.className = "site";
            const host = document.createElement("span");
            host.className = "host";
            host.textContent = item.host;
            site.append(host);
            if (item.origin && item.origin !== `https://${item.host}`) {
                const origin = document.createElement("span");
                origin.className = "origin";
                origin.textContent = item.origin;
                site.append(origin);
            }

            const user = document.createElement("span");
            user.className = item.username ? "user" : "user empty";
            user.textContent = item.username || "No username";

            const isShown = revealed.has(item.id);
            const secret = document.createElement("span");
            secret.className = isShown ? "secret revealed" : "secret";
            secret.textContent = isShown ? revealed.get(item.id) : "••••••••";

            const actions = document.createElement("div");
            actions.className = "actions";
            actions.append(
                makeButton(isShown ? "Hide" : "Show", "show-btn", async () => {
                    if (isShown) {
                        revealed.delete(item.id);
                        render();
                        return;
                    }
                    busy = true;
                    render();
                    try {
                        const res = await api.call("reveal", { id: item.id });
                        setStatus("");
                        revealed.set(item.id, res.password);
                    } catch (err) {
                        setStatus(err instanceof Error ? err.message : String(err), true);
                    } finally {
                        busy = false;
                        render();
                    }
                }),
                makeButton(confirmingDelete === item.id ? "Confirm delete" : "Delete", "danger delete-btn", async () => {
                    if (confirmingDelete !== item.id) {
                        confirmingDelete = item.id;
                        render();
                        return;
                    }
                    confirmingDelete = null;
                    busy = true;
                    render();
                    try {
                        await api.call("delete", { id: item.id });
                        revealed.delete(item.id);
                        setStatus("");
                        await refresh();
                    } catch (err) {
                        setStatus(err instanceof Error ? err.message : String(err), true);
                    } finally {
                        busy = false;
                        render();
                    }
                }),
            );

            row.append(site, user, secret, actions);
            savedList.append(row);
        }

        neverSection.hidden = never.length === 0;
        for (const item of never) {
            const row = document.createElement("div");
            row.className = "row never-row";
            row.dataset.origin = item.origin;

            const site = document.createElement("div");
            site.className = "site";
            const host = document.createElement("span");
            host.className = "host";
            host.textContent = item.origin;
            site.append(host);

            const actions = document.createElement("div");
            actions.className = "actions";
            actions.append(
                makeButton("Remove", "remove-never-btn", async () => {
                    busy = true;
                    render();
                    try {
                        await api.call("deleteNever", { origin: item.origin });
                        setStatus("");
                        await refresh();
                    } catch (err) {
                        setStatus(err instanceof Error ? err.message : String(err), true);
                    } finally {
                        busy = false;
                        render();
                    }
                }),
            );

            row.append(site, actions);
            neverList.append(row);
        }

        if (!hasAny) {
            if (statusLine.hidden)
                setStatus("No saved passwords");
        } else if (logins.length === 0 && never.length === 0 && needle) {
            setStatus("No matching passwords");
        } else if (!statusLine.classList.contains("error")) {
            setStatus("");
        }
    }

    async function refresh() {
        try {
            const res = await api.call("list");
            startOver.hidden = !res.unreadable;
            startOver.textContent = "Start over";
            if (res.unreadable) {
                state = { logins: [], never: [] };
                revealed.clear();
                render();
                setStatus("Saved passwords could not be read", true);
                return;
            }
            state = {
                logins: Array.isArray(res.logins) ? res.logins : [],
                never: Array.isArray(res.never) ? res.never : [],
            };
            const validIds = new Set(state.logins.map(item => item.id));
            for (const id of [...revealed.keys()]) {
                if (!validIds.has(id))
                    revealed.delete(id);
            }
            if (statusLine.classList.contains("error"))
                setStatus("");
            render();
        } catch (err) {
            state = { logins: [], never: [] };
            revealed.clear();
            savedSection.hidden = true;
            neverSection.hidden = true;
            searchWrap.hidden = true;
            setStatus(err instanceof Error ? err.message : String(err), true);
        }
    }

    startOver.addEventListener("click", async () => {
        if (startOver.textContent !== "Confirm start over") {
            startOver.textContent = "Confirm start over";
            return;
        }
        startOver.disabled = true;
        try {
            await api.call("startOver");
            setStatus("");
            await refresh();
        } catch (err) {
            setStatus(err instanceof Error ? err.message : String(err), true);
        } finally {
            startOver.disabled = false;
        }
    });
    queryInput.addEventListener("input", render);
    document.addEventListener("visibilitychange", () => {
        if (document.hidden)
            clearRevealed();
    });
    api.on("changed", () => {
        revealed.clear();
        refresh();
    });
    api.on("hide", data => {
        if (data && typeof data.id === "string" && revealed.delete(data.id))
            render();
    });

    refresh();
})();
