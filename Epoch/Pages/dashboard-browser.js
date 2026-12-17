/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";

// Labels describe a snapshot. Only the native window can turn a row key
// into an action. There are no web addresses, tab IDs or file paths here.
window.epochBrowserCards = ({ $, el, key, action, call, empty, failed }) => {
    const kinds = ["recent", "bookmarks", "downloads", "tabs", "spend"];
    const messages = {
        recent:"Recent visits will appear here.",
        bookmarks:"Bookmark a page to keep it here.",
        downloads:"No downloads in this profile yet.",
        tabs:"Open another web page to see it here."
    };
    const list = kind => $(kind + "List");
    const serial = {}, scheduled = {}, retry = new Set();
    let owner, enabled = [], reset;
    const weekday = new Intl.DateTimeFormat(undefined, {weekday:"short", timeZone:"UTC"});
    function paintUsage(data) {
        clearTimeout(reset);
        if (!data.enabled) {
            list("spend").replaceChildren(empty("Chat is off for this profile."));
            return;
        }
        const amount = el("div", "usageAmount");
        amount.append(el("strong", "", data.price), el("small", "", "Today · UTC"));
        const trend = el("div", "usageTrend");
        trend.setAttribute("aria-label", "Requests over seven days");
        for (const point of data.bars) {
            const bar = el("span", "");
            bar.title = weekday.format(new Date(point.at)) + " · " + point.requests + (point.requests === 1 ? " request" : " requests");
            const fill = el("i", "");
            fill.style.height = point.percent + "%";
            bar.append(fill);
            trend.append(bar);
        }
        amount.append(trend);
        const info = el("div", "usageInfo");
        info.append(el("strong", "", data.requests + " of " + data.limit + " requests"));
        if (data.budget) info.append(el("span", "", data.total + " / " + data.budget));
        const track = el("div","usageTrack");
        const fill = el("i","");
        fill.style.width = data.percent + "%";
        track.title = data.percent + "% of daily " + (data.budget ? "budget" : "requests");
        track.append(fill);
        const notes = [];
        if (data.unpriced) notes.push(data.unpriced + " without a price");
        if (data.held) notes.push(data.held + " reserved");
        else if (data.incomplete) notes.push(data.incomplete + " pending");
        if (!notes.length) notes.push("Estimated from saved rates");
        const view = el("div", "usageBody");
        view.append(amount, info, track, el("small", "",notes.join(" · ")));
        list("spend").replaceChildren(view);
        reset = setTimeout(() => invalidate("spend"), data.refresh);
    }

    function entry(kind, item) {
        const download = kind === "downloads";
        const line = el(download ? "a" : "button", "row");
        line.title = item.host ? item.title + " · " + item.host : item.title;
        if (download) {
            line.href = "about:downloads";
            line.classList.toggle("running", item.active);
            if (item.progress != null) {
                const progress = el("span","usageTrack");
                const fill = el("i","");
                fill.style.width = item.progress + "%";
                progress.append(fill);
                line.append(progress);
            }
        } else {
            line.onclick = action(async () => {
                try { await call("browserOpen",{ ...key(), kind, key:item.key }); }
                catch (error) { invalidate(kind); failed(error); }
            });
        }
        line.append(el("strong","",item.title), el("small","",item.detail));
        return line;
    }
    function clear(kind) {
        serial[kind] = (serial[kind] || 0) + 1;
        retry.delete(kind);
        clearTimeout(scheduled[kind]);
        if (kind === "spend") clearTimeout(reset);
        list(kind).replaceChildren();
    }
    async function read(kind) {
        clearTimeout(scheduled[kind]);
        if (document.hidden || !enabled.includes(kind)) return;
        retry.delete(kind);
        const version = serial[kind] = (serial[kind] || 0) + 1;
        const edit = key();
        try {
            const reply = await call("browserRead", { ...edit, kind });
            if (version !== serial[kind] || document.hidden) return;
            if (kind === "spend") return paintUsage(reply);
            const items = reply.items.map(item => entry(kind, item));
            if (!items.length) items.push(empty(messages[kind]));
            list(kind).replaceChildren(...items);
        } catch {
            if (version !== serial[kind] || document.hidden) return;
            if (edit.revision !== key().revision) return invalidate(kind);
            retry.add(kind);
            list(kind).replaceChildren(empty("Refresh this list in the active tab.", "Retry", () => read(kind)));
        }
    }
    function invalidate(kind) {
        if (!enabled.includes(kind) || document.hidden) return;
        clearTimeout(scheduled[kind]);
        scheduled[kind] = setTimeout(() => read(kind), 45);
    }
    function render(board) {
        const previous = owner === board.id ? enabled : [];
        owner = board.id;
        enabled = document.hidden ? [] : kinds.filter(kind => board.widgets.includes(kind));
        for (const kind of kinds) {
            if (!enabled.includes(kind)) clear(kind);
            else if (!previous.includes(kind)) {
                clear(kind);
                read(kind);
            } else if (retry.has(kind)) invalidate(kind);
        }
    }
    function suspend() {
        for (const kind of enabled) clear(kind);
        enabled = [];
    }
    $("tabReload").onclick = () => read("tabs");
    // A visible board in an inactive window can't read the native stores.
    // Retry just the missed sources once its window comes back to the front.
    window.addEventListener("focus", () => retry.forEach(invalidate));
    return { render, suspend, invalidate, accepts:kind => kinds.includes(kind) };
};
