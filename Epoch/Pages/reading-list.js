/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const el = (tag, text, cls) => {
        const node = document.createElement(tag);
        node.textContent = text;
        if (cls) node.className = cls;
        return node;
    };
    const bridge = epoch.scoped("reading");
    const query = new URLSearchParams(location.search);
    const narrow = matchMedia("(max-width: 760px)");
    const date = new Intl.DateTimeFormat(undefined, { month: "short", day: "numeric" });
    let filter = query.get("filter") || "all";
    let current, saved, prefs, selection, rows = [], listSeq = 0, pageSeq = 0;
    let messageTimer, scrollTimer, searchTimer, pendingScroll, painting = false;
    let speechAvailable = false, unreadCount = 0, speech;
    const player = (action, data = {}) => call("player", { action, ...data });

    function notify(message, note) {
        clearTimeout(messageTimer);
        $("notice").textContent = message;
        if (note) {
            const link = el("a", "Open note");
            link.href = "about:notes?id=" + encodeURIComponent(note);
            link.target = "_blank";
            link.rel = "noopener";
            $("notice").append(link);
        }
        $("notice").hidden = false;
        messageTimer = setTimeout(() => $("notice").hidden = true, note ? 6000 : 3200);
    }
    function failure(error) { notify(error.message || "Reading list is unavailable"); }
    const action = fn => event => Promise.resolve().then(() => fn(event)).catch(failure);
    async function call(method, payload) {
        const reply = await bridge.call(method, payload);
        if (!reply?.ok) throw new Error(reply?.message || "Reading list is unavailable");
        return reply;
    }
    function closePopovers(except) {
        for (const pop of document.querySelectorAll(".popover")) {
            if (pop !== except) pop.hidden = true;
        }
    }
    function togglePopover(id) {
        closePopovers($(id));
        $(id).hidden = !$(id).hidden;
    }
    document.addEventListener("pointerdown", e => {
        if (!e.target.closest(".popover, #type, #options, #showMarks")) closePopovers();
    });
    function empty(message) {
        pageSeq++;
        painting = false;
        pendingScroll = null;
        closePopovers();
        current = null;
        $("progress").style.width = "0";
        $("reader").hidden = $("actions").hidden = $("highlight").hidden = true;
        $("body").replaceChildren();
        $("blank").hidden = false;
        $("emptyTitle").textContent = message || "Nothing saved yet";
        $("emptyHint").hidden = !!message;
        document.title = "Reading list";
    }
    function syncRows() {
        for (const row of $("rows").querySelectorAll(".row"))
            row.setAttribute("aria-current", row.dataset.id === current?.id ? "true" : "false");
        $("next").hidden = !rows.some(row => row.id !== current?.id && !row.read);
    }
    async function list() {
        const seq = ++listSeq;
        const data = await call("list", { query: $("search").value, filter });
        if (seq !== listSeq) return;
        $("total").textContent = data.total;
        $("unread").textContent = data.unread || "";
        unreadCount = data.unread;
        speechControls();
        for (const button of $("filters").children)
            button.setAttribute("aria-pressed", String(button.dataset.filter === filter));
        rows = data.items;
        const elements = [];
        for (const row of rows) {
            const button = el("button", "", row.read ? "row" : "row unread");
            button.dataset.id = row.id;
            const source = el("small", "");
            source.append(el("span", row.host), el("time", row.at > 0 && row.at < 8.64e15 ? date.format(new Date(row.at)) : ""));
            button.append(source, el("strong", row.title), el("span", row.excerpt, "excerpt"));
            button.onclick = action(() => open(row.id, narrow.matches));
            elements.push(button);
        }
        if (!rows.length) elements.push(el("p", data.total ? "No matching articles" : "No saved articles"));
        $("rows").replaceChildren(...elements);
        syncRows();
    }

    function paintHighlights() {
        const ranges = [];
        $("marks").replaceChildren();
        for (const mark of current.marks) {
            const block = mark.block == null ? null : $("body").children[mark.block];
            const node = block?.firstChild;
            if (node && node.data.slice(mark.start, mark.start + mark.quote.length) === mark.quote) {
                const range = new Range();
                range.setStart(node, mark.start);
                range.setEnd(node, mark.start + mark.quote.length);
                ranges.push(range);
            }
            const holder = el("div", "");
            const passage = el("button", mark.quote, "passage");
            passage.onclick = () => {
                if (block) block.scrollIntoView({ block: "center" });
                else notify("Passage saved separately");
                closePopovers();
            };
            const remove = el("button", "×");
            remove.setAttribute("aria-label", "Remove highlight");
            remove.onclick = action(() => edit("unmark", { mark: mark.id }));
            holder.append(passage, remove);
            $("marks").append(holder);
        }
        if (CSS.highlights) {
            CSS.highlights.delete("passages");
            if (ranges.length) CSS.highlights.set("passages", new Highlight(...ranges));
        }
        $("showMarks").hidden = $("highlightsNote").hidden = !current.marks.length;
        $("showMarks").querySelector("span").textContent = current.marks.length;
    }

    function paintArticle(result) {
        current = result.item;
        saved = result.saved;
        $("blank").hidden = true;
        $("actions").hidden = $("reader").hidden = false;
        $("title").textContent = document.title = current.title;
        $("source").href = $("openSource").href = current.url;
        $("source").querySelector("span").textContent = current.host;
        $("minutes").textContent = result.minutes + " min read";
        $("save").hidden = saved;
        $("read").hidden = $("remove").hidden = !saved;
        $("read").textContent = current.read ? "Mark unread" : "Mark read";
        $("partial").hidden = !current.partial;
        speechControls();
        const tags = { heading: "h3", title: "h3", quote: "blockquote", code: "pre" };
        const content = document.createDocumentFragment();
        current.blocks.forEach(({kind, text}, index) => {
            const node = el(tags[kind] || "p", text, kind);
            node.dataset.block = index;
            content.append(node);
        });
        $("body").replaceChildren(content);
        paintHighlights();
        syncRows();
    }
    function progress() {
        const view = $("reader");
        const height = view.scrollHeight - view.clientHeight;
        $("progress").style.width = (height ? 100 * view.scrollTop / height : 0) + "%";
    }
    function flushPosition() {
        clearTimeout(scrollTimer);
        if (pendingScroll) call("position", pendingScroll).catch(failure);
        pendingScroll = null;
    }
    $("reader").onscroll = () => {
        progress();
        if (!current || !saved || painting) return;
        pendingScroll = { id: current.id, scroll: Math.max(0, Math.round($("reader").scrollTop)) };
        clearTimeout(scrollTimer);
        scrollTimer = setTimeout(flushPosition, 450);
    };
    document.addEventListener("visibilitychange", () => { if (document.hidden) flushPosition(); });
    window.addEventListener("pagehide", flushPosition);
    async function open(id, focus = false, position, fromPlayer = false) {
        if (!fromPlayer && speech && id !== speech.id) await player("stop");
        flushPosition();
        const seq = ++pageSeq;
        const result = await call("get", { id });
        if (seq !== pageSeq) return;
        if (focus) document.body.classList.add("focus");
        closePopovers();
        $("highlight").hidden = true;
        painting = true;
        paintArticle(result);
        try {
            const url = new URL(location.href);
            url.hash = "";
            url.searchParams.set("id", id);
            history.replaceState(null, "", url);
        } catch { /* An opaque WebUI origin may refuse history changes. */ }
        await document.fonts.ready;
        requestAnimationFrame(() => {
            if (seq !== pageSeq) return;
            $("reader").scrollTop = position ?? result.scroll;
            progress();
            followSpeech();
            requestAnimationFrame(() => painting = false);
        });
    }

    function speechControls() {
        $("listen").hidden = !speechAvailable || (!unreadCount && !speech);
        $("listen").querySelector("span").textContent = speech ? "Return to playback" : "Listen to unread";
        $("speak").hidden = !speechAvailable;
        $("speak").setAttribute("aria-pressed", String(!!speech));
        $("speak").title = speech ? "Stop playback" : "Read aloud";
        $("speak").setAttribute("aria-label", $("speak").title);
    }

    function followSpeech() {
        CSS.highlights?.delete("speech");
        if (!speech || current?.id !== speech.id) return;
        const block = speech.block == null ? $("title") : $("body").children[speech.block];
        const node = block?.firstChild;
        if (!node || node.length < speech.start + speech.length) return;
        const range = new Range();
        range.setStart(node, speech.start);
        range.setEnd(node, speech.start + speech.length);
        CSS.highlights?.set("speech", new Highlight(range));
        if (speech.paused) return;
        const bounds = range.getBoundingClientRect();
        const view = $("reader").getBoundingClientRect();
        if (bounds.top < view.top + 10 || bounds.bottom > view.bottom - 20)
            $("reader").scrollTop += bounds.top - view.top - view.height * .25;
    }
    bridge.on("voice", action(async state => {
        speech = state.playing ? state : null;
        $("player").hidden = !speech;
        document.body.classList.toggle("speaking", !!speech);
        speechControls();
        if (!speech) {
            followSpeech();
            if (state.message || state.done) notify(state.message || "Playback finished");
            return;
        }
        $("voiceState").textContent = state.paused ? "Paused" : "Listening";
        $("phrase").textContent = state.part + " / " + state.parts;
        $("elapsed").style.width = 100 * state.part / state.parts + "%";
        $("pause").querySelector("use").setAttribute("href", state.paused ? "#playIcon" : "#pauseIcon");
        $("pause").title = state.paused ? "Resume" : "Pause";
        $("pause").setAttribute("aria-label", $("pause").title);
        $("skip").hidden = !state.queue || !state.remaining;
        $("skip").title = "Skip article · " + state.remaining + " left";
        $("backward").disabled = state.part === 1;
        $("advance").disabled = state.part === state.parts;
        $("speed").textContent = state.rate / 100 + "×";
        if (current?.id !== state.id) await open(state.id, narrow.matches, 0, true);
        else followSpeech();
    }));
    $("listen").onclick = action(() => {
        if (!speech) return player("queue");
        document.body.classList.add("focus");
        followSpeech();
    });
    $("speak").onclick = action(() => speech ? player("stop") : player("play", { id: current.id }));
    $("pause").onclick = action(() => player(speech.paused ? "resume" : "pause"));
    $("speed").onclick = action(() => player("rate", { rate: speech.rate === 200 ? 75 : speech.rate + 25 }));
    $("backward").onclick = action(() => player("previous"));
    $("advance").onclick = action(() => player("next"));
    $("skip").onclick = action(() => player("skip"));
    $("stop").onclick = action(() => player("stop"));
    async function edit(method, data = {}) {
        const id = current.id;
        const scroll = $("reader").scrollTop;
        const result = await call(method, { id, ...data });
        if (current?.id === id) await open(result.id, false, scroll);
        await list();
    }
    function paintPrefs(value) {
        prefs = value;
        const root = document.documentElement;
        root.dataset.font = prefs.font;
        root.dataset.tone = prefs.tone;
        root.style.setProperty("--size", prefs.size + "px");
        $("size").textContent = prefs.size + " px";
        $("larger").disabled = prefs.size >= 30;
        $("smaller").disabled = prefs.size <= 15;
        for (const button of $("prefs").querySelectorAll("[data-font], [data-tone]"))
            button.setAttribute("aria-pressed", String(button.dataset.font === prefs.font || button.dataset.tone === prefs.tone));
    }
    $("prefs").onclick = action(async event => {
        const button = event.target.closest("button");
        if (!button) return;
        const next = { ...prefs, ...button.dataset };
        if (button.id === "larger") next.size++;
        if (button.id === "smaller") next.size--;
        paintPrefs((await call("preferences", next)).prefs);
        progress();
    });
    document.addEventListener("selectionchange", () => {
        $("highlight").hidden = true;
        selection = null;
        const sel = getSelection();
        if (!current || !sel.rangeCount || sel.isCollapsed) return;
        const range = sel.getRangeAt(0);
        const block = range.startContainer.parentElement?.closest("[data-block]");
        if (!block || range.endContainer !== range.startContainer || block.firstChild !== range.startContainer) return;
        const quote = range.toString().trim();
        if (!quote) return;
        selection = { block: Number(block.dataset.block), start: range.startOffset + range.toString().indexOf(quote), quote };
        const rect = range.getBoundingClientRect();
        const button = $("highlight");
        button.hidden = false;
        button.style.left = Math.max(8, Math.min(innerWidth - button.offsetWidth - 8, rect.left + rect.width / 2 - button.offsetWidth / 2)) + "px";
        button.style.top = Math.max(6, rect.top - 42) + "px";
    });
    $("highlight").onpointerdown = event => event.preventDefault();
    $("highlight").onclick = action(async () => {
        if (!selection) return;
        const mark = selection;
        getSelection().removeAllRanges();
        await edit("mark", mark);
    });
    $("read").onclick = action(() => edit("read", { read: !current.read }));
    $("save").onclick = action(() => edit("save"));
    $("showMarks").onclick = () => togglePopover("marks");
    $("options").onclick = () => togglePopover("menu");
    $("type").onclick = () => togglePopover("prefs");
    $("toggle").onclick = () => document.body.classList.toggle("focus");
    $("remove").onclick = () => { closePopovers(); $("confirm").showModal(); };
    $("cancel").onclick = () => $("confirm").close();
    $("delete").onclick = action(async () => {
        $("confirm").close();
        flushPosition();
        await call("remove", { id: current.id });
        empty();
        document.body.classList.remove("focus");
        await list();
        if (rows.length) await open(rows[0].id);
    });
    async function makeNote(highlights) {
        closePopovers();
        const result = await call("note", { id: current.id, highlights });
        notify("Note created", result.id);
    }
    $("makeNote").onclick = action(() => makeNote(false));
    const printCurrent = action(async nonce => {
        closePopovers();
        const result = await epoch.invoke("paper:preview", { id: current?.id, nonce });
        if (!result?.ok) throw new Error(result?.message || "Open an article first");
    });
    $("exportPaper").onclick = () => printCurrent();
    epoch.on("paper:request", printCurrent);
    $("highlightsNote").onclick = action(() => makeNote(true));
    $("next").onclick = action(() => {
        const next = rows.find(row => !row.read && row.id !== current.id);
        if (next) return open(next.id, narrow.matches);
    });
    $("filters").onclick = action(event => {
        const button = event.target.closest("button");
        if (!button) return;
        filter = button.dataset.filter;
        return list();
    });
    $("search").oninput = () => {
        clearTimeout(searchTimer);
        searchTimer = setTimeout(action(list), 130);
    };
    document.addEventListener("keydown", event => {
        if (event.key === "Escape") {
            if ($("confirm").open) return;
            if (document.querySelector(".popover:not([hidden])")) closePopovers();
            else document.body.classList.remove("focus");
        }
        if (event.key === "/" && !event.metaKey && !event.ctrlKey && event.target !== $("search")) {
            event.preventDefault();
            document.body.classList.remove("focus");
            $("search").focus();
        }
    });
    bridge.on("changed", action(async data => {
        if (current && data?.read === current.id) {
            current.read = true;
            $("read").textContent = "Mark unread";
        }
        await list();
        if (saved && current && filter === "all" && !$("search").value && !rows.some(row => row.id === current.id)) {
            empty();
            if (rows.length) await open(rows[0].id);
        }
    }));
    (async () => {
        paintPrefs((await call("preferences")).prefs);
        speechAvailable = await player("support").then(value => value.available, () => false);
        await list();
        const ticket = new URLSearchParams(location.hash.slice(1)).get("listen");
        if (ticket && speechAvailable) {
            try {
                await player("redeem", { ticket });
                return;
            } catch (error) { failure(error); }
        }
        const id = query.get("id");
        if (id || rows.length) await open(id || rows[0].id, !!id);
        else empty();
    })().catch(error => {
        empty(error.message);
        if (narrow.matches) document.body.classList.add("focus");
    });
})();
