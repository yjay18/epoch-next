/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("spaces");
    const make = (tag, cls, text) => {
        const node = document.createElement(tag);
        if (cls) node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    };
    function icon(id) {
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        const use = document.createElementNS(svg.namespaceURI, "use");
        use.setAttribute("href", "#" + id);
        svg.setAttribute("aria-hidden", "true");
        svg.append(use);
        return svg;
    }
    const identity = item => ({ id: item.id, revision: item.revision });
    const plural = n => n + (n === 1 ? " tab" : " tabs");
    const date = new Intl.DateTimeFormat(undefined, { day: "numeric", month: "short", year: "numeric" });
    let selected, editing, removing, draft, choices, colors, focus, color;
    let version = 0, pending = false, timer;
    function notice(text, error = false) {
        $("notice").textContent = text;
        $("notice").classList.toggle("error", error);
        $("notice").hidden = !text;
    }
    function failed(error) {
        const reason = error.message || "Spaces are unavailable";
        if ($("editor").open) $("feedback").textContent = reason;
        else notice(reason, true);
    }
    async function call(method, fields = {}) {
        const reply = await bridge.call(method, fields);
        if (!reply?.ok) throw new Error(reply?.message || "Spaces are unavailable");
        return reply;
    }
    function action(fn) {
        return () => {
            if (pending) return;
            pending = true;
            notice("");
            $("feedback").textContent = "";
            Promise.resolve().then(fn).catch(failed).finally(() => { pending = false; });
        };
    }
    function details(tab, pages, index) {
        const wrap = make("span", "details");
        const pair = pages.splits?.find(p => p.left === index || p.right === index);
        const group = pages.groups?.find(g => g.slots.includes(index));
        const position = pair ? (pair.left === index ? " · Left pane" : " · Right pane") : "";
        const label = group ? " · " + group.name : "";
        wrap.append(make("strong", "", tab.title), make("small", "", new URL(tab.url).host + label + position));
        return wrap;
    }
    function markCurrent() {
        for (const row of $("list").children) {
            if (row.dataset.id === selected?.id) row.setAttribute("aria-current", "true");
            else row.removeAttribute("aria-current");
        }
    }
    function show(item, live = false) {
        selected = item;
        markCurrent();
        $("open").hidden = $("content").hidden = !item;
        document.title = item ? item.name + " · Spaces" : "Spaces";
        $("canvas").dataset.color = item?.color || "coral";
        $("pages").replaceChildren();
        if (!item) {
            $("title").textContent = $("query").value.trim() ? "No matches" : "Save your first space";
            $("subtitle").textContent = $("query").value.trim()
                ? "Try a different space name, page or site."
                : "Keep a set of tabs together and reopen them in a new window.";
            return;
        }
        $("title").textContent = item.name;
        $("subtitle").textContent = "Saved " + date.format(new Date(item.at));
        $("open").querySelector("span").textContent = live ? "Switch to window" : "Open space";
        const blank = !item.pages.tabs.length;
        $("count").textContent = blank ? "Starts on Home" : plural(item.pages.tabs.length);
        $("note").hidden = blank;
        $("loadHint").textContent = blank
            ? "Open this space to start browsing. Choose Edit and Use this window when you’re ready to keep a set of tabs."
            : "Your starting tab and its split partner load first. Other tabs load when you select them.";
        $("pages").replaceChildren(...item.pages.tabs.map((tab, i) => {
            const row = make("a");
            row.href = tab.url;
            row.target = "_blank";
            row.rel = "noopener noreferrer";
            row.title = tab.url;
            const host = new URL(tab.url).hostname.replace(/^www\./, "");
            row.append(make("span", "letter", host[0]?.toUpperCase()), details(tab, item.pages, i));
            if (tab.pinned) {
                const pin = make("span", "flag");
                pin.title = "Pinned";
                pin.setAttribute("aria-label", "Pinned");
                pin.append(icon("pin"));
                row.append(pin);
            }
            if (i === item.pages.focus) row.append(make("span", "flag", "Opens first"));
            row.append(icon("arrow"));
            return row;
        }));
    }
    async function select(item, seq = ++version) {
        const info = await call("get", identity(item));
        if (seq !== version) return;
        show(info.space, info.live);
        document.querySelector("main").scrollTop = 0;
    }
    async function list(id = selected?.id) {
        const seq = ++version;
        const response = await call("list", { query: $("query").value });
        if (seq !== version) return;
        $("blank").disabled = $("create").disabled = response.total >= 32;
        $("query").disabled = false;
        colors = response.colors;
        $("list").replaceChildren(...response.items.map(item => {
            const row = make("button");
            row.dataset.id = item.id;
            row.dataset.color = item.color;
            row.append(icon("stack"), make("span", "", item.name), make("small", "", item.count));
            row.title = item.name;
            row.onclick = action(() => select(item));
            return row;
        }));
        const current = response.items.find(item => item.id === id) || response.items[0];
        if (current) await select(current, seq);
        else show(null);
    }
    $("query").oninput = () => {
        ++version;
        clearTimeout(timer);
        timer = setTimeout(() => list().catch(failed), 90);
    };
    $("open").onclick = action(async () => {
        const info = await call("open", identity(selected));
        if (info.space.id === selected?.id) show(info.space, info.live);
    });
    $("note").onclick = action(async () => {
        const reply = await call("note", identity(selected));
        notice(plural(reply.count) + " saved to Notes");
        const link = make("a", "", "Open note");
        link.href = "about:notes?id=" + encodeURIComponent(reply.id);
        link.target = "_blank";
        link.rel = "noopener";
        $("notice").append(link);
    });
    $("remove").onclick = () => {
        removing = identity(selected);
        $("confirmTitle").textContent = "Delete “" + selected.name + "”?";
        $("confirm").showModal();
    };
    $("keep").onclick = () => $("confirm").close();
    $("erase").onclick = action(async () => {
        $("confirm").close();
        await call("remove", removing);
        await list();
    });
    function setColor(value) {
        color = value;
        $("editor").dataset.color = color;
        for (const button of $("colors").children)
            button.setAttribute("aria-pressed", String(button.dataset.color === color));
    }
    function included() {
        return choices.flatMap((item,i) => item.check.checked ? [i] : []);
    }
    function checkChoices() {
        const kept = included();
        const blank = !choices.length;
        if (!kept.includes(focus)) focus = kept[0] ?? 0;
        $("included").textContent = blank ? "Starts on Home" : kept.length + " of " + plural(choices.length);
        $("editHint").textContent = blank
            ? "A blank space opens in its own window. You can add tabs later."
            : "Choose the pages to keep and one to open first. Addresses, titles, pins, groups and splits are saved.";
        $("all").hidden = blank;
        $("all").textContent = kept.length === choices.length ? "Clear all" : "Select all";
        $("save").disabled = (!blank && !kept.length) || kept.length > 128 || !$("name").value.trim();
        $("feedback").textContent = kept.length > 128 ? "Choose up to 128 tabs" : "";
        for (const [i, item] of choices.entries()) {
            item.first.disabled = !item.check.checked;
            item.first.setAttribute("aria-pressed", String(i === focus));
            item.label.textContent = i === focus ? "Opens first" : "Open first";
        }
    }
    function paintChoices(pages) {
        focus = pages.focus;
        choices = [];
        $("choices").replaceChildren(...pages.tabs.map((tab, i) => {
            const row = make("div", "choice");
            const title = make("label");
            const check = make("input");
            check.type = "checkbox";
            check.checked = true;
            check.onchange = checkChoices;
            title.title = tab.url;
            title.append(check, details(tab, pages, i));
            const first = make("button");
            const label = make("span");
            first.append(icon("check"), label);
            first.onclick = () => { focus = i; checkChoices(); };
            first.setAttribute("aria-label", "Open " + tab.title + " first");
            choices.push({ check, first, label });
            row.append(title, first);
            return row;
        }));
        checkChoices();
    }
    function edit(item, preview, name) {
        editing = item ? identity(item) : null;
        draft = preview?.draft;
        const pages = preview?.pages || item.pages;
        const blank = !pages.tabs.length;
        $("editTitle").textContent = item ? "Edit space" : blank ? "New space" : "Save this window";
        $("replace").hidden = !item && !blank;
        $("name").value = name ?? item?.name ?? "";
        $("colors").replaceChildren(...colors.map(value => {
            const button = make("button");
            button.dataset.color = value;
            button.append(icon("check"));
            button.setAttribute("aria-label", value);
            button.title = value[0].toUpperCase() + value.slice(1);
            button.onclick = () => setColor(value);
            return button;
        }));
        setColor(item?.color || colors[$("list").children.length % colors.length]);
        paintChoices(pages);
        $("editor").showModal();
        $("choices").scrollTop = 0;
        $("name").focus();
    }
    $("blank").onclick = action(async () => edit(null, await call("blank")));
    $("create").onclick = action(async () => edit(null, await call("preview")));
    $("edit").onclick = () => edit(selected);
    $("name").oninput = checkChoices;
    $("name").onkeydown = event => {
        if (event.key === "Enter" && !event.isComposing && !$("save").disabled) $("save").click();
    };
    $("all").onclick = () => {
        const check = included().length !== choices.length;
        for (const item of choices) item.check.checked = check;
        checkChoices();
    };
    $("replace").onclick = action(async () => {
        const preview = await call("preview");
        if (!$("editor").open) {
            await call("discard", { draft: preview.draft });
            return;
        }
        draft = preview.draft;
        paintChoices(preview.pages);
        $("replace").hidden = true;
        $("save").textContent = editing ? "Replace tabs" : "Save space";
    });
    $("cancel").onclick = () => $("editor").close();
    $("editor").onclose = () => {
        if ($("editor").open) return;
        if (draft) call("discard", { draft }).catch(() => {});
        draft = editing = null;
        $("choices").replaceChildren();
        choices = [];
        $("save").textContent = "Save space";
    };
    $("save").onclick = action(async () => {
        const info = await call("save", { ...editing, ...(draft ? { draft } : {}), name: $("name").value, color, focus, keep: included() });
        draft = null;
        $("editor").close();
        $("query").value = "";
        await list(info.space.id);
    });
    bridge.on("changed", () => { if (!pending) list().catch(failed); });
    window.addEventListener("focus", () => {
        if (!pending && colors && !$("editor").open) list().catch(failed);
    });
    async function start() {
        const ticket = /^#editor=([0-9a-f]{32})$/.exec(location.hash)?.[1];
        if (ticket) history.replaceState(null, "", "about:spaces");
        await list(new URLSearchParams(location.search).get("id"));
        if (ticket) {
            try {
                const info = await call("takeEditor", {ticket});
                if (!$("editor").open) edit(info.space, info.space ? null : info, info.name);
            } catch (error) { failed(error); }
        }
    }
    start().catch(error => {
        $("title").textContent = "Spaces unavailable";
        $("subtitle").textContent = error.message;
        $("blank").disabled = $("create").disabled = $("query").disabled = true;
    });
})();
