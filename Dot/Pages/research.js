/*
 * Copyright (c) 2026-present, the Dot developers.
 */
(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = dot.scoped("research");
    let state, entries = [], pending = false, tabs = [], toastTimer, expiry, generation = 0;
    const element = (tag, cls, text) => {
        const node = document.createElement(tag);
        if (cls) node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    };
    function icon(name) {
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        const use = document.createElementNS(svg.namespaceURI, "use");
        svg.setAttribute("aria-hidden", "true");
        use.setAttribute("href", "#" + name);
        svg.append(use);
        return svg;
    }
    function link(url, label) {
        const a = element("a", "", label);
        a.href = url;
        a.title = url;
        a.target = "_blank";
        a.rel = "noopener noreferrer";
        a.append(icon("out"));
        return a;
    }
    function toast(text, note) {
        clearTimeout(toastTimer);
        $("notice").textContent = text;
        if (note) $("notice").append(link("about:notes?id=" + encodeURIComponent(note), "Open note"));
        $("notice").hidden = false;
        toastTimer = setTimeout(() => $("notice").hidden = true, 4800);
    }
    function failed(error) {
        toast(error.message || "Couldn’t update research");
    }
    function labelBox(target, full = false) {
        const box = element("div", "labelBox");
        box.append(element("strong", "", target.title || target.url));
        if (target.title) box.append(element("span", "host", full ? target.url : target.host));
        return box;
    }
    const selected = id => [...$(id).querySelectorAll("input:checked")].map(box => box.value);
    const many = (n, item) => n + " " + item + (n === 1 ? "" : "s");
    function action(name, label, fn, disabled = false) {
        const button = element("button");
        button.title = label;
        button.setAttribute("aria-label", label);
        button.append(icon(name));
        button.disabled = disabled;
        button.addEventListener("click", fn);
        return button;
    }
    function choice(target, checked) {
        const label = element("label", "choice");
        const box = element("input");
        box.type = "checkbox";
        box.checked = checked;
        box.value = target.key;
        label.append(box, labelBox(target, true));
        return label;
    }

    async function call(method, fields = {}) {
        const result = await bridge.call(method, { revision: state?.revision, ...fields });
        if (!result?.ok) throw new Error(result?.message || "Research unavailable");
        return result;
    }

    function controls() {
        const n = entries.length;
        const max = state?.remaining ?? 0;
        $("review").disabled = pending || !$("goal").value.trim() || !n || n > max;
        $("count").textContent = n + " of " + max + " sources";
        $("openLinks").disabled = n >= max || pending;
        $("openTabs").disabled = pending;
        for (const id of ["start", "edit", "resume"]) $(id).disabled = pending;
        const included = selected("evidence").length;
        $("included").textContent = many(included, "passage") + " selected";
        $("save").disabled = $("ask").disabled = !included || pending;
        $("ask").hidden = !state?.enabled;
        $("toggle").textContent = included === $("evidence").querySelectorAll("input").length ? "Deselect all" : "Select all";
        const next = selected("suggestions").length;
        for (const box of $("suggestions").querySelectorAll("input"))
            box.disabled = !box.checked && next >= max;
        $("follow").disabled = !next || pending;
        $("follow").textContent = next ? "Review " + many(next, "link") : "Review links";
        $("follow").append(icon("forward"));
    }
    function arrange(index, step) {
        const entry = entries.splice(index, 1)[0];
        if (step) entries.splice(index + step, 0, entry);
        editSources();
        const row = $("chosen").children[index + step];
        if (row) row.querySelector("button:not(:disabled)")?.focus();
    }
    function editSources() {
        $("chosen").replaceChildren();
        entries.forEach((entry, i) => {
            const row = element("div", "row");
            const buttons = element("div", "reorder");
            buttons.append(
                action("up", "Move up", () => arrange(i, -1), !i),
                action("down", "Move down", () => arrange(i, 1), i + 1 === entries.length),
                action("close", "Remove source", () => arrange(i, 0))
            );
            row.append(element("span", "number", i + 1), labelBox(entry), buttons);
            $("chosen").append(row);
        });
        controls();
    }
    function updatePicker() {
        const links = entries.filter(row => !row.key).length;
        const n = selected("tabList").length;
        $("pickCount").textContent = n + " selected";
        $("pick").disabled = n + links > state.remaining;
        $("pick").textContent = n ? "Use " + many(n, "tab") : "Done";
        for (const box of $("tabList").querySelectorAll("input"))
            box.disabled = !box.checked && n + links >= state.remaining;
    }
    async function chooseTabs() {
        if (pending) return;
        pending = true;
        controls();
        try {
            const data = await call("list");
            tabs = data.tabs;
            const keep = new Set(entries.map(row => row.key));
            $("tabList").replaceChildren();
            for (const tab of tabs) $("tabList").append(choice(tab, keep.has(tab.key)));
            if (!tabs.length)
                $("tabList").append(element("div", "empty", "No readable tabs here. Open a web page in this window or add a public link."));
            if (data.omitted)
                $("tabList").append(element("p", "empty", many(data.omitted, "tab") + " unavailable, still loading or asleep."));
            updatePicker();
            $("picker").showModal();
        } catch (e) { failed(e); }
        finally { pending = false; controls(); }
    }
    function entryKeys(list) {
        return list.map(entry => entry.key ? { key: entry.key } : { url: entry.url });
    }

    function plan() {
        const { phase, goal, receipt, steps } = state;
        const review = phase === "review", running = phase === "running", paused = phase === "paused";
        $("planTitle").textContent = goal;
        $("stage").textContent = review ? "Review your plan" : running ? "Reading sources" : "Research paused";
        $("planInfo").textContent = review
            ? (steps.some(item => item.kind === "link") ? "Dot will request each listed web link without cookies or scripts. Sites can still see the request. " : "Dot will read the selected tabs on this device. ")
                + "No text goes to Chat." + (steps.length > state.checkpoint ? " Dot will pause after " + state.checkpoint + " sources." : "")
            : paused ? "Resume the remaining steps or stop and keep what Dot has found."
                : "Pause at any time. Switching away from this tab pauses the run.";
        $("edit").hidden = $("start").hidden = !review;
        $("pause").hidden = !running;
        $("resume").hidden = !paused;
        $("stop").hidden = review;
        $("queueLabel").textContent = review ? "Planned sources" : "Progress";
        $("counter").textContent = review ? many(steps.length, "step") : receipt.length + " of " + (receipt.length + steps.length) + " complete";
        $("queue").replaceChildren();
        function add(target, index, badge, cls) {
            const row = element("div", "row");
            const n = element("span", "number " + cls, index + 1);
            if (cls === "read") n.replaceChildren(icon("check"));
            row.append(n, labelBox(target, true), element("span", "badge", badge));
            $("queue").append(row);
        }
        if (!review) receipt.forEach((item, i) => add(item.source, i, item.error ? "Skipped" : "Read", item.error ? "" : "read"));
        steps.forEach((step, i) => {
            const active = running && !i;
            add(step, i + (review ? 0 : receipt.length), active ? "Reading" : step.kind === "tab" ? "Open tab" : "Web link", active ? "active" : "");
        });
        $("live").textContent = $("stage").textContent + ". " + $("counter").textContent;
    }

    function excerpt(q, checked) {
        const card = element("div", "excerpt");
        const box = element("input");
        box.id = "q-" + q.id;
        box.type = "checkbox";
        box.checked = checked;
        box.value = q.id;
        const label = element("label");
        label.htmlFor = box.id;
        let pos = 0;
        for (const [start, length] of q.ranges) {
            label.append(q.text.slice(pos, start), element("mark", "", q.text.slice(start, start + length)));
            pos = start + length;
        }
        label.append(q.text.slice(pos));
        card.append(box, label, link(q.link, "Show in source"));
        return card;
    }
    function brief(preserve) {
        const { receipt, evidence } = state;
        $("briefTitle").textContent = state.goal;
        $("outcome").textContent = state.phase === "stopped" ? "Stopped" : "Research brief";
        const matches = evidence.filter(e => e.matched).length;
        $("total").textContent = many(evidence.length, "source") + " read · " + matches + (matches === 1 ? " match" : " matches");
        $("done").textContent = many(receipt.length, "step");
        $("visits").replaceChildren();
        for (const row of receipt) {
            const item = element("div", "visit" + (row.error ? " failed" : ""));
            const box = element("div", "labelBox");
            box.append(element("strong", "", row.source.host), element("span", "", row.error || (row.source.kind === "tab" ? "Open tab" : "Web link")));
            item.append(icon(row.error ? "close" : "check"), box);
            $("visits").append(item);
        }
        $("cost").textContent = "No model calls" + (state.interrupted ? " · " + state.interrupted + " interrupted" : "") + " · " + state.remaining + " steps left";
        $("evidence").replaceChildren();
        evidence.forEach((item, index) => {
            const article = element("article");
            const head = element("div", "articleHead");
            const source = element("div", "source");
            source.append(element("h3", "", item.source.title), element("span", "host", item.source.host));
            head.append(element("span", "index", String(index + 1).padStart(2, "0")), source, link(item.source.url, "Open"));
            article.append(head);
            if (!item.matched) article.append(element("div", "info", "No matching terms. Here’s a sample of the page."));
            if (item.partial) article.append(element("div", "info", "This source was shortened."));
            for (const q of item.quotes)
                article.append(excerpt(q, preserve.has(q.id) ? preserve.get(q.id) : item.matched));
            $("evidence").append(article);
        });
        if (!evidence.length)
            $("evidence").append(element("p", "empty", "No passages collected. See the run receipt for details or start a new brief."));
        $("actions").hidden = $("toggle").hidden = !evidence.length;
        $("more").hidden = !state.suggested?.length;
        $("suggestions").replaceChildren();
        for (const target of state.suggested || []) $("suggestions").append(choice(target, false));
    }
    function show(result, top = true) {
        if (!result.ok) return failed(new Error(result.message));
        const before = state;
        state = result;
        const ready = state.phase === "ready";
        const done = state.phase === "done" || state.phase === "stopped";
        $("editor").hidden = !ready;
        $("plan").hidden = ready || done;
        $("brief").hidden = !done;
        $("reset").hidden = ready || state.phase === "running";
        if (ready) {
            $("goal").value = state.goal;
            editSources();
        } else if (done) {
            const old = new Map([...$("evidence").querySelectorAll("input")].map(box => [box.value, box.checked]));
            brief(old);
            $("live").textContent = $("outcome").textContent + ". " + $("total").textContent;
        } else plan();
        controls();
        if (top && before?.phase !== state.phase) window.scrollTo(0, 0);
        clearTimeout(expiry);
        expiry = setTimeout(clear, 15 * 60 * 1000);
    }
    async function change(method, fields) {
        if (pending) return;
        const token = ++generation;
        pending = true;
        controls();
        try {
            const reply = await call(method, fields);
            if (token !== generation) return;
            if (method === "note") toast("Saved to Notes", reply.id);
            else if (method !== "chat") show(reply);
        } catch (e) { failed(e); }
        finally { pending = false; controls(); }
    }
    async function clear() {
        clearTimeout(expiry);
        ++generation;
        entries = []; tabs = [];
        for (const modal of document.querySelectorAll("dialog[open]")) modal.close();
        for (const id of ["tabList", "suggestions", "evidence", "visits", "queue", "chosen"]) $(id).replaceChildren();
        for (const id of ["planTitle", "briefTitle"]) $(id).textContent = "";
        $("goal").value = $("addresses").value = "";
        $("notice").hidden = true;
        try { show(await call("reset")); }
        catch { location.replace("about:research"); }
    }

    $("goal").oninput = controls;
    $("openTabs").onclick = chooseTabs;
    $("tabList").onchange = updatePicker;
    $("closePicker").onclick = () => $("picker").close();
    $("pick").onclick = () => {
        const keys = new Set(selected("tabList"));
        entries = entries.filter(row => !row.key || keys.has(row.key));
        for (const row of tabs) if (keys.has(row.key) && !entries.some(e => e.key === row.key)) entries.push(row);
        $("picker").close();
        editSources();
    };
    $("openLinks").onclick = () => { $("links").showModal(); $("addresses").focus(); };
    $("closeLinks").onclick = () => $("links").close();
    $("add").onclick = () => {
        const rows = $("addresses").value.split(/\r?\n/).map(s => s.trim()).filter(Boolean);
        if (!rows.length) return $("addresses").focus();
        if (entries.length + rows.length > state.remaining) {
            $("addresses").setCustomValidity("Add up to " + many(state.remaining - entries.length, "link"));
            $("addresses").reportValidity();
            return;
        }
        entries.push(...rows.map(url => ({ url })));
        $("addresses").value = "";
        $("links").close();
        editSources();
    };
    $("addresses").oninput = () => $("addresses").setCustomValidity("");
    $("review").onclick = () => change("plan", { goal:$("goal").value, entries:entryKeys(entries) });
    $("follow").onclick = () => change("plan", { goal:state.goal, entries:selected("suggestions").map(key => ({ key })) });
    for (const id of ["start", "pause", "stop", "resume", "edit"]) $(id).onclick = () => change(id);
    $("suggestions").onchange = $("evidence").onchange = controls;
    $("toggle").onclick = () => {
        const boxes = [...$("evidence").querySelectorAll("input")];
        const value = boxes.some(box => !box.checked);
        for (const box of boxes) box.checked = value;
        controls();
    };
    $("save").onclick = () => change("note", { keep:selected("evidence") });
    $("ask").onclick = () => change("chat", { keep:selected("evidence") });
    $("reset").onclick = () => $("clear").showModal();
    $("fresh").onclick = clear;
    $("keep").onclick = () => $("clear").close();
    bridge.on("progress", step => { ++generation; show(step); });
    bridge.on("enabled", enabled => { if (state) { state.enabled = enabled; controls(); } });
    document.addEventListener("visibilitychange", () => {
        if (document.hidden && state?.phase === "running") change("pause");
    });
    call("init", { draft:new URLSearchParams(location.hash.slice(1)).get("draft") }).then(result => show(result))
        .catch(e => { $("unavailable").hidden = false; $("reason").textContent = e.message; });
})();
