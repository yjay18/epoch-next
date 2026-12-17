/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("research");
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
        $("routines").hidden = !state || ["running", "paused"].includes(state.phase);
        for (const id of ["routines", "saveRoutine", "commitRoutine", "confirmRepeat"]) $(id).disabled = pending;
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
        $("stage").textContent = review ? (state.routine ? "Review · " + state.routine.name : "Review your plan") : running ? "Reading sources" : "Research paused";
        $("planInfo").textContent = review
            ? (steps.some(item => item.kind === "link") ? "Epoch Next will request each listed web link without cookies or scripts. Sites can still see the request. " : "Epoch Next will read the selected tabs on this device. ")
                + "No text goes to Chat." + (steps.length > state.checkpoint ? " Epoch Next will pause after " + state.checkpoint + " sources." : "")
            : paused ? "Resume the remaining steps or stop and keep what Epoch Next has found."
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
        routineSummary();
        evidence.forEach((item, index) => {
            const article = element("article");
            const head = element("div", "articleHead");
            const source = element("div", "source");
            source.append(element("h3", "", item.source.title), element("span", "host", item.source.host));
            head.append(element("span", "index", String(index + 1).padStart(2, "0")), source, link(item.source.url, "Open"));
            article.append(head);
            if (state.report?.changed) {
                const changed = state.report.changed[index];
                article.append(element("div", changed ? "delta changed" : "delta", changed ? "Passages changed" : "Passages unchanged"));
            }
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
        editing = null;
        $("routineName").value = "";
        for (const id of ["tabList", "suggestions", "evidence", "visits", "queue", "chosen", "routineList", "runSummary", "routineTopic", "routineWarning"]) $(id).replaceChildren();
        for (const id of ["planTitle", "briefTitle"]) $(id).textContent = "";
        $("goal").value = $("addresses").value = "";
        $("notice").hidden = true;
        try { show(await call("reset")); }
        catch { location.replace("about:research"); }
    }

    // Saved plans are created from the native receipt. The page can suggest
    // names and reminders. Only native code can resolve an open tab.
    const shortDate = new Intl.DateTimeFormat(undefined, { day:"numeric", month:"short", hour:"2-digit", minute:"2-digit" });
    let editing, reminderTimer;
    const week = ["Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"];
    for (const [i, day] of week.entries()) {
        const button = element("button", "", day);
        button.value = String(i + 1);
        button.onclick = () => button.setAttribute("aria-pressed", String(button.getAttribute("aria-pressed") !== "true"));
        $("week").append(button);
    }
    const identity = item => ({ id:item.id, version:item.version });
    function updateBadge(count) {
        $("due").hidden = !count;
        $("due").textContent = count || "";
        $("routines").title = count ? count + " due for review" : "Saved routines";
    }
    async function refreshBadge() {
        clearTimeout(reminderTimer);
        if (!state || document.hidden) return;
        try {
            const result = await call("due");
            updateBadge(result.due);
            clearTimeout(reminderTimer);
            if (result.nextDue && !document.hidden)
                reminderTimer = setTimeout(refreshBadge, Math.max(1000, result.nextDue - Date.now() + 200));
        } catch { /* The owning tab must be active. Retry on visibility. */ }
    }
    function routineSummary() {
        $("saveRoutine").hidden = !state.canSave;
        const summary = $("runSummary");
        summary.replaceChildren();
        summary.hidden = !state.routine;
        if (!state.routine) return;
        summary.append(element("strong", "", state.routine.name));
        if (state.report?.error) summary.append(state.report.error);
        else if (state.report?.changed) {
            const count = state.report.changed.filter(Boolean).length;
            summary.append(count ? "Passages changed in " + many(count, "source") : "The displayed passages are unchanged");
            summary.append(" since " + shortDate.format(state.report.previous) + ".");
        } else summary.append("Routine saved. Review it again from Routines.");
    }
    function drawLibrary(result) {
        const list = $("routineList");
        list.replaceChildren();
        $("libraryError").hidden = true;
        updateBadge(result.due);
        if (!result.items.length) list.append(element("div", "empty", "Run a brief, then choose Save routine in its receipt. You can set a reminder for any day of the week."));
        for (const item of result.items) {
            const row = element("div", "routineRow");
            const status = element("div", item.due ? "routineStatus ready" : "routineStatus");
            const message = item.due ? "Due for review" : item.reminder?.paused ? "Reminders paused"
                : item.nextDue ? "Next review " + shortDate.format(item.nextDue) : "On demand";
            status.append(icon(item.reminder ? "dial" : "repeat"), message + " · " + many(item.runs, "check"));
            row.append(status, element("h3", "", item.name), element("p", "", item.goal));
            const details = element("details");
            details.append(element("summary", "", many(item.sources.length, "source") + " · Checked " + shortDate.format(item.checked)));
            for (const source of item.sources)
                details.append(element("div", "routineAddress", (source.tab ? "Open tab" : "Web link") + " · " + source.url));
            const buttons = element("div", "routineActions");
            const edit = element("button", "editRoutine", "Edit");
            edit.onclick = () => editRoutine(item);
            buttons.append(edit);
            if (item.due) {
                const skip = element("button", "quiet", "Skip this time");
                skip.onclick = () => routineAction("skipRoutine", identity(item), "libraryError");
                buttons.append(skip);
            }
            const review = element("button", "primary loadRoutine", "Review plan");
            review.append(icon("forward"));
            review.onclick = () => {
                if (state.phase !== "ready" || entries.length || $("goal").value.trim())
                    confirmAction(item, false);
                else routineAction("loadRoutine", identity(item), "libraryError");
            };
            buttons.append(review);
            row.append(details, buttons);
            list.append(row);
        }
    }
    function editRoutine(item) {
        editing = item;
        $("routineName").value = item?.name || "";
        $("routineTopic").textContent = item?.goal || state.goal;
        $("deleteRoutine").hidden = !item;
        $("remind").checked = !!item?.reminder;
        $("calendar").hidden = !$("remind").checked;
        $("reminderTime").value = item?.reminder?.time || "09:00";
        $("paused").checked = !!item?.reminder?.paused;
        const days = item?.reminder?.days || [1,2,3,4,5];
        for (const day of $("week").children)
            day.setAttribute("aria-pressed", String(days.includes(Number(day.value))));
        $("routineEditorTitle").textContent = item ? "Edit routine" : "Save routine";
        $("commitRoutine").textContent = item ? "Save changes" : "Save routine";
        $("routineError").hidden = true;
        $("routineEditor").showModal();
        $("routineName").focus();
    }
    function confirmAction(item, remove) {
        $("routineConfirmTitle").textContent = remove ? "Delete this routine?" : "Replace the current brief?";
        $("routineWarning").textContent = remove
            ? "This removes " + item.name + " and its reminders. Any notes you saved will stay in your library."
            : "Opening " + item.name + " will clear the current brief. You can review its sources before running it.";
        $("confirmError").hidden = true;
        $("confirmRepeat").textContent = remove ? "Delete" : "Review plan";
        $("confirmRepeat").onclick = () => routineAction(remove ? "deleteRoutine" : "loadRoutine", identity(item), "confirmError");
        $("routineConfirm").showModal();
    }
    async function routineAction(method, fields, errorId) {
        if (pending) return;
        const token = ++generation;
        pending = true;
        controls();
        try {
            const reply = await call(method, fields);
            if (token !== generation) return;
            $("routineConfirm").close();
            $("routineEditor").close();
            if (method === "saveRoutine" || method === "loadRoutine") {
                $("library").close();
                if (method === "loadRoutine") {
                    tabs = [];
                    entries = reply.steps.map(item => item.kind === "link" ? { url:item.url } : item);
                    for (const id of ["evidence", "visits", "suggestions", "tabList", "chosen"]) $(id).replaceChildren();
                    $("goal").value = reply.goal;
                }
                show(reply);
                if (method === "saveRoutine") toast("Routine saved");
            } else {
                if (reply.state) {
                    if (reply.state.phase === "ready") { entries = []; tabs = []; }
                    show(reply.state);
                }
                drawLibrary(reply);
                if (!$("library").open) $("library").showModal();
            }
        } catch (e) {
            if (errorId && $(errorId).closest("dialog").open) {
                $(errorId).textContent = e.message;
                $(errorId).hidden = false;
            } else failed(e);
        } finally { pending = false; controls(); }
    }
    $("routines").onclick = () => routineAction("routines", {});
    $("closeLibrary").onclick = () => $("library").close();
    $("saveRoutine").onclick = () => editRoutine(null);
    $("remind").onchange = () => $("calendar").hidden = !$("remind").checked;
    $("cancelRoutine").onclick = () => $("routineEditor").close();
    $("deleteRoutine").onclick = () => confirmAction(editing, true);
    $("cancelRepeat").onclick = () => $("routineConfirm").close();
    $("commitRoutine").onclick = () => {
        const days = [...$("week").children].filter(d => d.getAttribute("aria-pressed") === "true").map(d => Number(d.value));
        const fields = { name:$("routineName").value, reminder:$("remind").checked ?
            {days, time:$("reminderTime").value, paused:$("paused").checked} : null };
        if (editing) Object.assign(fields, identity(editing));
        routineAction(editing ? "editRoutine" : "saveRoutine", fields, "routineError");
    };
    bridge.on("reminders", refreshBadge);
    bridge.on("openLibrary", () => {
        if (!$("routines").hidden && !document.querySelector("dialog[open]")) $("routines").click();
    });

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
        refreshBadge();
    });
    call("init", { draft:new URLSearchParams(location.hash.slice(1)).get("draft") }).then(result => {
        show(result);
        refreshBadge();
        if (new URLSearchParams(location.search).get("view") === "routines") $("routines").click();
    })
        .catch(e => { $("unavailable").hidden = false; $("reason").textContent = e.message; });
})();
