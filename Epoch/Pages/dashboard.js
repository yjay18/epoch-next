/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("dashboard");
    const names = { tasks:"Tasks", focus:"Focus", notes:"Notes", reading:"Reading list", links:"Quick links", spaces:"Spaces", inbox:"Inbox", watches:"Watches", insights:"Data charts", clocks:"World clocks", countdown:"Countdowns", habits:"Habits", recent:"Recently visited", bookmarks:"Bookmarks", downloads:"Downloads", tabs:"Other tabs", spend:"Chat usage" };
    const colors = { coral:"#e67756", amber:"#e0a653", moss:"#669677", blue:"#6a98c3", violet:"#937cc4", rose:"#d67994" };
    const day = new Intl.DateTimeFormat(undefined, { weekday:"long", day:"numeric", month:"long" });
    const short = new Intl.DateTimeFormat(undefined, { month:"short", day:"numeric" });
    const sources = ["spaces", "reading", "notes", "inbox", "insights"];
    const dirty = new Set(sources);
    const versions = {};
    let state, board, scene, layoutKey, creating, composing, deleting, config, pending = false;
    let sequence = 0, messageTimer, tickTimer, todayTimer, refreshTimer, measuredAt, changed = false;
    let remaining = 0, timerStatus = "";
    const key = () => ({ id:board.id, revision:board.revision });
    const el = (tag, cls, text) => {
        const node = document.createElement(tag);
        if (cls) node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    };
    function iconButton(symbol, title, action) {
        const button = el("button", "icon");
        button.title = title;
        button.setAttribute("aria-label", title);
        button.type = "button";
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        const use = document.createElementNS(svg.namespaceURI, "use");
        use.setAttribute("href", "#" + symbol);
        svg.setAttribute("aria-hidden", "true");
        svg.append(use);
        button.append(svg);
        button.onclick = action;
        return button;
    }
    function row(title, subtitle, href) {
        const link = el("a", "row");
        link.href = href;
        link.target = "_blank";
        link.rel = "noopener noreferrer";
        link.title = title;
        link.append(el("strong", "", title), el("small", "", subtitle));
        return link;
    }
    function notify(message, href, label) {
        clearTimeout(messageTimer);
        $("notice").textContent = message;
        if (href) {
            const link = el("a", "", label);
            link.href = href;
            link.target = "_blank";
            link.rel = "noopener";
            $("notice").append(link);
        }
        $("notice").hidden = false;
        messageTimer = setTimeout(() => $("notice").hidden = true, 4800);
    }
    function failed(error) {
        const feedback = document.querySelector("dialog[open] .feedback");
        const message = error?.message || "Dashboard unavailable";
        if (feedback) {
            feedback.hidden = false;
            feedback.textContent = message;
        } else if (board) notify(message);
        else {
            $("error").hidden = false;
            $("error").textContent = message;
        }
    }
    async function call(method, payload = {}) {
        const result = await bridge.call(method, payload);
        if (!result?.ok) throw new Error(result?.message || "Dashboard unavailable");
        return result;
    }
    function openDialog(dialog) {
        dialog.querySelector(".feedback").hidden = true;
        dialog.showModal();
    }
    function action(fn) {
        return event => {
            event?.preventDefault();
            if (pending) return;
            pending = true;
            Promise.resolve().then(() => fn(event)).catch(failed).finally(() => {
                pending = false;
                if (changed) schedule();
            });
        };
    }
    async function mutate(method, fields = {}, edit = key()) {
        const reply = await call(method, { ...edit, ...fields });
        if (method === "note") {
            notify("Note saved", "about:notes?id=" + encodeURIComponent(reply.id), "Open note");
            return;
        }
        sequence++;
        render(reply);
    }
    function empty(message, label, onClick) {
        const item = el("div", "empty", message);
        if (label) {
            const button = el("button", "", label);
            button.type = "button";
            button.onclick = onClick;
            item.append(button);
        }
        return item;
    }
    function showDate() {
        clearTimeout(todayTimer);
        if (document.hidden) return;
        const now = new Date();
        $("today").textContent = day.format(now);
        const midnight = new Date(now);
        midnight.setHours(24,0,0,0);
        todayTimer = setTimeout(() => {
            showDate();
            if (board) habits.render(board);
        }, midnight - now + 100);
    }
    function summary() {
        const open = board.tasks.filter(task => !task.done).length;
        const parts = [];
        if (board.widgets.includes("tasks"))
            parts.push(open ? open + (open === 1 ? " task left" : " tasks left") : board.tasks.length ? "Tasks complete" : "No tasks yet");
        if (board.widgets.includes("focus"))
            parts.push(timerStatus === "running" ? "Focus in progress" : timerStatus === "done" ? "Focus complete" : timerStatus === "paused" ? "Focus paused" : board.timer.minutes + " min focus");
        $("summary").textContent = parts.join("  ·  ");
    }

    function paintTasks() {
        const done = board.tasks.filter(task => task.done).length;
        $("progress").textContent = board.tasks.length ? done + " / " + board.tasks.length : "";
        $("clear").hidden = !done;
        const items = board.tasks.map(task => {
            const line = el("div","task");
            const box = el("input");
            box.type = "checkbox";
            box.id = "task-" + task.id;
            box.checked = task.done;
            box.onchange = action(async () => {
                const checked = box.checked;
                box.disabled = true;
                try { await mutate("check", { item:task.id, done:checked }); }
                catch (error) { box.checked = task.done; box.disabled = false; throw error; }
            });
            const label = el("label","label",task.label);
            label.htmlFor = box.id;
            label.title = task.label;
            line.append(box, label,
                iconButton("pencil","Edit task",() => compose("renameTask", task)),
                iconButton("cross","Delete task",action(() => mutate("removeTask", { item:task.id }))));
            return line;
        });
        if (!items.length) items.push(empty("What would you like to finish today?"));
        const top = $("todo").scrollTop;
        $("todo").replaceChildren(...items);
        $("todo").scrollTop = top;
    }
    $("addTask").onsubmit = action(async () => {
        const label = $("task").value;
        await mutate("addTask", { label });
        if ($("task").value === label) $("task").value = "";
        $("todo").scrollTop = $("todo").scrollHeight;
        $("task").focus();
    });
    $("clear").onclick = () => confirm("clearDone", {}, "Clear completed tasks?", "Only completed tasks on this dashboard will be deleted.", "Clear");

    function tick() {
        clearTimeout(tickTimer);
        if (!board || document.hidden || !board.widgets.includes("focus")) return;
        const timer = board.timer;
        const ms = timer.status === "running" ? Math.max(0, timer.remaining - (performance.now() - measuredAt)) : timer.remaining;
        const seconds = Math.ceil(ms / 1000);
        remaining = seconds;
        timerStatus = ms > 0 ? timer.status : "done";
        $("remaining").textContent = String(Math.floor(seconds / 60)).padStart(2, "0") + ":" + String(seconds % 60).padStart(2, "0");
        $("status").textContent = { running:"Focusing", done:"Complete", paused:"Paused", ready:"Ready" }[timerStatus];
        $("arc").style.strokeDashoffset = String(100 - (ms / (timer.minutes * 60000)) * 100);
        $("start").textContent = { running:"Pause", done:"Start again", paused:"Resume", ready:"Start" }[timerStatus];
        $("duration").disabled = timerStatus === "running";
        $("reset").disabled = timerStatus === "ready";
        if (timerStatus === "running") tickTimer = setTimeout(tick, ms % 1000 + 15);
        else if (!remaining) summary();
    }
    $("duration").onchange = action(async () => {
        try { await mutate("timer", {command:"duration", minutes:Number($("duration").value)}); }
        catch (error) { $("duration").value = board.timer.minutes; throw error; }
    });
    $("start").onclick = action(() => mutate("timer", { command:timerStatus === "running" ? "pause" : "start" }));
    $("reset").onclick = action(() => mutate("timer", { command:"reset" }));

    function paintLinks() {
        const items = board.links.map(link => {
            const wrap = el("div","entry");
            const anchor = row(link.label, new URL(link.url).host, link.url);
            anchor.title = link.url;
            wrap.append(anchor, iconButton("cross","Remove link",() => confirm("removeLink", {item:link.id}, "Remove this link?", link.label, "Remove")));
            return wrap;
        });
        if (!items.length) items.push(empty("Keep sites you use often here.", "Add link", () => compose("addLink")));
        $("shortcuts").replaceChildren(...items);
    }
    // Board-specific summaries never contain the source table or filter query.
    function paintChart(items) {
        const choice = $("insightChoice");
        const previous = choice.value;
        choice.replaceChildren(...items.map(item => {
            const option = el("option","",item.label);
            option.value = item.id;
            return option;
        }));
        choice.hidden = items.length < 2;
        const list = $("insightsList");
        list.replaceChildren();
        choice.onchange = null;
        if (!items.length) {
            list.append(empty("Open a table in Files and pin a chart here."));
            return;
        }
        choice.value = items.some(item => item.id === previous) ? previous : items[0].id;
        const show = () => {
            const item = items.find(row => row.id === choice.value);
            if (!item) return;
            const card = el("div", "insightCard");
            const link = el("a", "insightName", item.label);
            link.href = "about:files#file=" + encodeURIComponent(item.file) + "&view=" + encodeURIComponent(item.id);
            link.title = item.title + " · Open " + item.name;
            const total = el("strong", "insightTotal", item.stats.display);
            total.title = item.stats.display;
            const chart = el("div", "insightPlot");
            epochDataChart.draw(chart,item,true);
            const detail = [item.stats.matches.toLocaleString() + (item.stats.matches === 1 ? " row" : " rows")];
            if (item.filtered) detail.push("Filtered");
            if (item.stats.missing) detail.push(item.stats.missing + " missing");
            if (item.stats.groups > item.stats.points.length)
                detail.push((item.line ? "First " : "Top ") + item.stats.points.length + " of " + item.stats.groups);
            detail.push(item.name);
            const note = el("small",item.stale ? "insightStale" : "",item.stale ? "Last good value · Review the source file" : detail.join(" · "));
            note.title = item.title + " · " + new Date(item.updated).toLocaleString();
            card.append(link,total,chart,note);
            list.replaceChildren(card);
        };
        choice.onchange = show;
        show();
    }

    async function source(kind) {
        if (!board?.widgets.includes(kind) || document.hidden) return;
        dirty.delete(kind);
        const seq = versions[kind] = (versions[kind] || 0) + 1;
        const list = $(kind + "List");
        try {
            const result = await call(kind,kind === "insights" ? {board:board.id} : {});
            if (versions[kind] !== seq) return;
            if (kind === "insights") return paintChart(result.items);
            const rows = result.items.slice(0,4).map(item => {
                if (kind === "inbox") {
                    const button = el("button", "row");
                    button.append(el("strong", "", item.title), el("small", "", item.host || short.format(new Date(item.at))));
                    button.onclick = () => showInbox(item.id);
                    return button;
                }
                if (kind === "reading") return row(item.title, item.host, "about:reading-list?id=" + encodeURIComponent(item.id));
                if (kind === "notes") return row(item.title, short.format(new Date(item.at)), "about:notes?id=" + encodeURIComponent(item.id));
                const link = row(item.name, item.count + (item.count === 1 ? " tab" : " tabs"), "about:spaces?id=" + encodeURIComponent(item.id));
                const mark = el("span","bullet");
                mark.style.backgroundColor = colors[item.color];
                link.prepend(mark);
                return link;
            });
            if (kind === "reading") $("unread").textContent = result.total ? result.total + " unread" : "";
            if (kind === "inbox") $("clipCount").textContent = result.total || "";
            if (!rows.length) rows.push(kind === "notes"
                ? empty("Capture an idea for later.", "Write a note", () => compose("note"))
                : kind === "inbox" ? empty("Save a page with /capture.", "Open inbox", () => showInbox())
                : kind === "spaces" ? empty("Save a window in Spaces to see it here.") : empty("Choose “Save to reading list” on a page to keep it here."));
            list.replaceChildren(...rows);
        } catch {
            if (versions[kind] !== seq) return;
            if (!list.children.length) list.append(empty("Couldn’t load " + names[kind].toLowerCase(), "Retry", () => source(kind)));
            else notify("Couldn’t refresh " + names[kind].toLowerCase());
        }
    }
    function render(data) {
        const switched = board?.id !== data.board.id;
        state = data;
        board = data.board;
        measuredAt = performance.now();
        timerStatus = board.timer.status;
        $("error").hidden = true;
        document.documentElement.dataset.scene = board.scene;
        setTitle();
        $("banner").hidden = false;
        $("create").disabled = data.full;
        $("openInbox").disabled = false;
        $("customise").disabled = false;
        $("undoLayout").hidden = !board.undo;
        $("undoLayout").title = board.undo ? "Restore “" + board.undo.name + "” · " + board.undo.widgets.length + " widgets · " + board.undo.scene : "";
        $("title").textContent = $("title").title = board.name;
        if (switched) {
            versions.insights = (versions.insights || 0) + 1;
            paintChart([]);
            dirty.add("insights");
            $("task").value = "";
            if (!initialInbox) setAddress();
        }
        $("boards").replaceChildren(...data.boards.map(item => {
            const button = el("button","",item.name);
            button.dataset.id = item.id;
            button.title = item.name + " · " + item.command;
            button.setAttribute("aria-current",String(item.id === board.id));
            button.onclick = action(() => open(item.id));
            return button;
        }));
        $("compactBoards").replaceChildren(...data.boards.map(item => {
            const option = el("option", "", item.name);
            option.value = item.id;
            return option;
        }));
        $("compactBoards").disabled = false;
        $("compactBoards").value = board.id;
        if (switched) $("boards").querySelector("[aria-current=true]")?.scrollIntoView({block:"nearest", inline:"nearest"});
        for (const id of data.widgets) $(id).hidden = !board.widgets.includes(id);
        if (config !== board.widgets.join(",")) {
            config = board.widgets.join(",");
            for (const id of board.widgets) $("widgets").append($(id));
        }
        const durations = data.durations.includes(board.timer.minutes) ? data.durations :
            [...data.durations, board.timer.minutes].sort((a,b) => a - b);
        $("duration").replaceChildren(...durations.map(minutes => {
            const option = el("option", "", minutes + " min");
            option.value = minutes;
            return option;
        }));
        $("duration").value = board.timer.minutes;
        const options = [];
        if (board.focus.count) options.push(board.focus.count + (board.focus.count === 1 ? " site" : " sites"));
        if (board.focus.quiet) options.push("quiet notifications");
        if (board.focus.panels) options.push("hide Chat");
        $("focusOptions").title = ["Focus settings", ...options].join(" · ");
        $("focusOptions").classList.toggle("configured", board.focus.configured);
        showDate();
        paintTasks();
        paintLinks();
        paintWatch();
        timeCards.render(board);
        habits.render(board);
        browserCards.render(board);
        summary();
        tick();
        for (const name of dirty) source(name);
    }
    async function open(id) {
        const seq = ++sequence;
        changed = false;
        const data = await call("get", { id });
        if (seq === sequence) render(data);
    }
    $("compactBoards").onchange = action(async () => {
        try { await open($("compactBoards").value); }
        finally { $("compactBoards").value = board.id; }
    });

    function compose(method, task) {
        composing = { method, item:task?.id, edit:key() };
        $("formTitle").textContent = {addLink:"Add quick link", note:"Quick note", renameTask:"Edit task"}[method];
        $("labelField").hidden = method === "note";
        $("label").required = method === "renameTask";
        $("label").maxLength = task ? 240 : 64;
        $("label").value = task?.label || "";
        $("urlField").hidden = method !== "addLink";
        $("url").required = method === "addLink";
        $("url").value = "";
        $("draft").hidden = method !== "note";
        $("draft").required = method === "note";
        $("draft").value = "";
        openDialog($("compose"));
        $(method === "note" ? "draft" : "label").focus();
    }
    $("newLink").onclick = () => compose("addLink");
    $("newNote").onclick = () => compose("note");
    $("capture").onsubmit = action(async () => {
        const { method, edit, item } = composing;
        const fields = method === "note" ? {text:$("draft").value}
            : method === "renameTask" ? {item, label:$("label").value}
            : {url:$("url").value, label:$("label").value};
        await mutate(method, fields, edit);
        $("compose").close();
    });

    function confirm(method, fields, title, message, button, edit = key()) {
        deleting = { method, fields, edit };
        $("confirmTitle").textContent = title;
        $("warning").textContent = message;
        $("delete").textContent = button;
        openDialog($("confirm"));
        $("confirm").querySelector("[data-cancel]").focus();
    }
    $("delete").onclick = action(async () => {
        await mutate(deleting.method, deleting.fields, deleting.edit);
        $("confirm").close();
    });

    function selectScene(value) {
        scene = value;
        for (const button of $("scenes").children)
            button.setAttribute("aria-pressed", String(button.dataset.scene === scene));
    }
    for (const button of $("scenes").children)
        button.onclick = () => selectScene(button.dataset.scene);

    function updateOrder() {
        const order = $("order");
        for (const choice of order.children) {
            const [up,down] = choice.querySelectorAll("button");
            up.disabled = choice === order.firstElementChild;
            down.disabled = choice === order.lastElementChild;
        }
    }
    function editLayout(create, name = "") {
        layoutKey = key();
        creating = create;
        $("layoutTitle").textContent = create ? "New dashboard" : "Edit layout";
        $("shortcut").textContent = create ? "" : board.command;
        $("shortcut").title = $("shortcut").textContent;
        $("remove").hidden = create || !board.removable;
        $("save").textContent = create ? "Create" : "Save";
        $("name").value = create ? name : board.name;
        selectScene(board.scene);
        const order = $("order");
        order.replaceChildren();
        {
            const enabledWidgets = create ? state.defaults : board.widgets;
            const all = new Set([...enabledWidgets, ...state.widgets]);
            for (const widget of all) {
                const choice = el("div", "choice");
                const enabled = el("input");
                enabled.type = "checkbox";
                enabled.checked = enabledWidgets.includes(widget);
                enabled.value = widget;
                const label = el("label");
                label.append(enabled, names[widget]);
                function move(up) {
                    const before = up ? choice.previousElementSibling : choice.nextElementSibling?.nextElementSibling;
                    order.insertBefore(choice, before || null);
                    updateOrder();
                    const buttons = choice.querySelectorAll("button");
                    const button = buttons[up ? 0 : 1];
                    (button.disabled ? buttons[up ? 1 : 0] : button).focus();
                }
                choice.append(label, iconButton("up", "Move " + names[widget] + " up", () => move(true)),
                    iconButton("down", "Move " + names[widget] + " down", () => move(false)));
                order.append(choice);
            }
            updateOrder();
        }
        openDialog($("layout"));
        if (create) document.title = "New dashboard";
        $("name").focus();
    }
    $("layout").addEventListener("close", setTitle);
    $("create").onclick = () => editLayout(true);
    $("customise").onclick = () => editLayout(false);
    $("undoLayout").onclick = action(async () => {
        await mutate("undoLayout");
        notify("Layout restored");
    });
    $("arrange").onsubmit = action(async () => {
        const fields = { name:$("name").value, scene };
        fields.widgets = [...$("order").querySelectorAll("input:checked")].map(box => box.value);
        await mutate(creating ? "create" : "layout", fields, layoutKey);
        $("layout").close();
        if (creating) notify("Open this dashboard with " + board.command);
    });
    $("remove").onclick = () => {
        $("layout").close();
        confirm("remove", {}, "Delete “" + board.name + "”?", "This deletes this dashboard’s tasks, links and timer. Your notes, articles and Spaces stay in their libraries.", "Delete", layoutKey);
    };

    // The page can address a saved watch by version. Actual source addresses,
    // matching and check results remain on the native side.
    let activeWatch, editingWatch, watchPending, watchTimeout;
    const watchStamp = new Intl.DateTimeFormat(undefined, { month:"short", day:"numeric", hour:"numeric", minute:"2-digit" });
    const watchKey = () => ({ id:board.id, watch:activeWatch.id, version:activeWatch.version });
    function plot(node, item) {
        node.hidden = false;
        if (!item.points) {
            const prior = item.history[1];
            node.textContent = prior ? "Previously " + prior.value : item.host;
            node.title = node.textContent;
            return;
        }
        node.title = item.history.length + " readings · " + item.host;
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        svg.setAttribute("class", "spark");
        svg.setAttribute("viewBox", "0 0 220 52");
        svg.setAttribute("preserveAspectRatio", "none");
        svg.setAttribute("aria-label", node.title);
        svg.setAttribute("role", "img");
        for (const [kind,points] of [["polygon","4,52 " + item.points + " 216,52"],["polyline",item.points]]) {
            const segment = document.createElementNS(svg.namespaceURI, kind);
            segment.setAttribute("points", points);
            svg.append(segment);
        }
        node.replaceChildren(svg);
    }
    function paintWatch(selected) {
        const items = board.watches;
        activeWatch = items.find(w => w.id === (selected || activeWatch?.id)) || items.find(w => w.alert) || items[0];
        $("noWatch").hidden = !!activeWatch;
        $("watchCard").hidden = $("watchEdit").hidden = !activeWatch;
        $("watchChoice").hidden = items.length < 2;
        $("watchChoice").replaceChildren(...items.map(w => {
            const option = el("option", "", (w.alert ? "• " : "") + w.label);
            option.value = w.id;
            return option;
        }));
        const w = activeWatch;
        if (watchPending && !items.some(row => row.version === watchPending)) {
            watchPending = null;
            clearTimeout(watchTimeout);
        }
        if (!w) return;
        $("watchChoice").value = w.id;
        $("watchLabel").textContent = w.label;
        $("watchLabel").title = w.label + " · History and alerts";
        $("watchValue").textContent = $("watchValue").title = w.value;
        $("watchDelta").textContent = w.delta || "";
        $("watchDelta").hidden = !w.delta;
        $("watchDelta").title = "Change from the previous reading";
        plot($("watchTrace"), w);
        const pending = watchPending === w.version;
        const problem = { closed:"Open the source tab", multiple:"Multiple tabs match", blocked:"Source unavailable", lost:"Pick this value again" };
        const status = $("watchStatus");
        status.textContent = w.paused ? "Checks paused" : pending ? "Checking…" : problem[w.status] || "Checked " + watchStamp.format(w.checked);
        status.title = status.textContent + " · Last good value " + watchStamp.format(w.checked);
        status.classList.toggle("issue", !w.paused && w.status !== "ok");
        $("watchAck").hidden = !w.alert;
        if (w.alert) $("watchAck").title = "Alert at " + watchStamp.format(w.alert) + " · Mark as read";
        $("watchCheck").disabled = !!watchPending;
        $("watchCheck").textContent = w.paused ? "Resume" : "Check now";
        $("watchSource").title = "Open " + w.host;
    }
    $("watchChoice").onchange = () => paintWatch($("watchChoice").value);
    $("watchSource").onclick = action(() => call("watchOpen",watchKey()));
    $("watchAck").onclick = action(() => mutate("watchAck",{},watchKey()));
    $("watchCheck").onclick = action(async () => {
        if (activeWatch.paused) return mutate("watchPause",{paused:false},watchKey());
        const key = watchKey();
        watchPending = key.version;
        paintWatch();
        try {
            await call("watchCheck",key);
            watchTimeout = setTimeout(() => {
                if (watchPending !== key.version) return;
                watchPending = null;
                changed = true;
                schedule();
            }, 12000);
        } catch (error) {
            watchPending = null;
            paintWatch();
            throw error;
        }
    });
    function ruleFields() {
        const rule = $("watchRule").value;
        const number = rule === "above" || rule === "below";
        const required = number || rule === "contains" || rule === "stops";
        $("watchConstraint").hidden = !required;
        $("watchLimit").required = required;
        $("watchLimit").type = number ? "number" : "text";
        $("watchLimit").step = "any";
        $("watchPrompt").textContent = number ? "Threshold" : "Text to match";
    }
    $("watchRule").onchange = ruleFields;
    $("watchEdit").onclick = $("watchLabel").onclick = () => {
        const item = activeWatch;
        editingWatch = { ...watchKey(), paused:item.paused, label:item.label };
        $("watchFull").textContent = item.value;
        $("watchOrigin").textContent = item.host;
        $("watchChanged").textContent = item.history.length === 1 ? "First reading" : item.history.length + " readings · " + watchStamp.format(item.changed);
        $("watchPastList").open = innerWidth > 580;
        if (item.points) plot($("watchPlot"),item);
        else $("watchPlot").hidden = true;
        $("watchHistory").replaceChildren(...item.history.map(sample => {
            const row = el("div", "watchSample");
            row.append(el("span","",sample.value),el("time","",watchStamp.format(sample.at)));
            return row;
        }));
        $("watchName").value = item.label;
        $("watchInterval").replaceChildren(...item.intervals.map(value => {
            const name = {0:"Manual only",60:"Every hour",360:"Every 6 hours",1440:"Once a day"}[value] || "Every " + value + " minutes";
            const option = el("option", "", name);
            option.value = value;
            return option;
        }));
        $("watchInterval").value = item.interval;
        $("watchRule").value = item.rule.kind;
        for (const option of $("watchRule").options)
            option.disabled = !item.numeric && ["above","below"].includes(option.value);
        ruleFields();
        $("watchLimit").value = item.rule.threshold ?? item.rule.text ?? "";
        $("watchPause").textContent = item.paused ? "Resume checks" : "Pause checks";
        openDialog($("watchPanel"));
    };
    $("watchForm").onsubmit = action(async () => {
        const rule = {kind:$("watchRule").value};
        if (["above","below"].includes(rule.kind)) rule.threshold = $("watchLimit").valueAsNumber;
        if (["contains","stops"].includes(rule.kind)) rule.text = $("watchLimit").value.trim();
        await mutate("watchSettings",{ label:$("watchName").value, interval:Number($("watchInterval").value), rule },editingWatch);
        $("watchPanel").close();
    });
    $("watchPause").onclick = action(async () => {
        await mutate("watchPause",{paused:!editingWatch.paused},editingWatch);
        $("watchPanel").close();
    });
    $("watchDelete").onclick = () => {
        $("watchPanel").close();
        confirm("watchRemove", {}, "Remove “" + editingWatch.label + "”?", "This removes the watch and all its readings. The source tab stays open.", "Remove",editingWatch);
    };

    // Rust owns the catalog and all capture data. Keep the current detail
    // and a short list of labels in the page only while the dialog is open.
    const launch = new URLSearchParams(location.hash.slice(1));
    const initialBoard = new URLSearchParams(location.search).get("id") || "work";
    let initialInbox = launch.has("inbox");
    let clips, clipRequest = 0, filterTimer;
    const clipKinds = { note:"Note", link:"Link", selection:"Selection" };
    const clipHint = "Use /capture on a page or right-click selected text to save it here.";
    function setTitle() {
        document.title = ($("captures").open ? "Capture inbox" : board.name) + " · Dashboard";
    }
    function setAddress() {
        try {
            const url = new URL(location.href);
            // Same-document edits to about: pages must keep the original query.
            if ($("captures").open) url.hash = initialBoard === board.id ? "inbox" : "inbox=" + board.id;
            else url.hash = initialBoard === board.id ? "" : "board=" + board.id;
            history.replaceState(null, "", url);
        } catch {
            // The hash only mirrors the view. If it cannot change, the dashboard still works.
        }
    }
    function clipMessage(message, note) {
        $("clipError").hidden = true;
        $("clipStatus").textContent = message || clipHint;
        if (note) {
            const link = el("a", "", "Open note");
            link.href = "about:notes?id=" + encodeURIComponent(note);
            link.target = "_blank";
            link.rel = "noopener";
            $("clipStatus").append(link);
        }
    }
    function drawClips(result) {
        const selected = result.current;
        clips = result;
        $("clipTotal").textContent = result.total + " / 50";
        $("clipUndo").hidden = !result.undo;
        $("clipRows").replaceChildren(...result.items.map(row => {
            const button = el("button");
            button.setAttribute("aria-current", String(row.id === selected?.id));
            const where = row.host || clipKinds[row.kind];
            button.append(el("strong", "", row.title), el("small", "", where + " · " + short.format(new Date(row.at))));
            button.onclick = () => readClips(row.id);
            return button;
        }));
        const chosen = $("clipRows").querySelector("[aria-current=true]");
        if (chosen) chosen.scrollIntoView({block:"nearest"});
        $("clipTaskForm").hidden = true;
        $("clipActions").hidden = false;
        $("clipDetail").hidden = !selected;
        $("clipEmpty").hidden = !!selected;
        $("clipEmpty").textContent = result.total ? "No captures match this search." : "Your inbox is empty. Save a link, a passage or a thought for later.";
        $("clipContent").scrollTop = 0;
        $("clipDetail").dataset.kind = selected?.kind || "";
        $("clipType").textContent = clipKinds[selected?.kind] || "";
        $("clipDate").textContent = selected ? day.format(new Date(selected.at)) : "";
        $("clipTitle").hidden = !selected?.url;
        $("clipTitle").textContent = selected?.title || "";
        $("clipQuote").hidden = !selected?.text;
        $("clipQuote").textContent = selected?.text || "";
        const link = $("clipSource");
        link.hidden = !selected?.url;
        if (selected?.url) link.href = selected.url;
        else link.removeAttribute("href");
        link.title = selected?.url || "";
        link.querySelector("span").textContent = selected?.host || "";
        $("clipTask").hidden = !board.widgets.includes("tasks");
    }
    async function readClips(item) {
        clearTimeout(filterTimer);
        const seq = ++clipRequest;
        if (!$("captures").open) return;
        try {
            const result = await call("inboxRead", { item, query:$("clipFilter").value });
            if (seq !== clipRequest) return;
            drawClips(result);
            clipMessage();
        } catch (error) {
            if (seq === clipRequest) failed(error);
        }
    }
    function showInbox(item) {
        openDialog($("captures"));
        setAddress();
        setTitle();
        $("clipFilter").value = "";
        $("clipInput").focus();
        readClips(item);
    }
    $("openInbox").onclick = $("allClips").onclick = () => showInbox();
    $("clipFilter").oninput = () => {
        clearTimeout(filterTimer);
        ++clipRequest;
        filterTimer = setTimeout(() => readClips(), 90);
    };
    function clipAction(method, message) {
        return action(async () => {
            const text = $("clipInput").value;
            const payload = method === "inboxAdd" ? {text} : {inboxRevision:clips.revision, item:clips.current?.id};
            const seq = ++clipRequest;
            clearTimeout(filterTimer);
            const result = await call(method, payload);
            if (method === "inboxAdd" && text === $("clipInput").value) $("clipInput").value = "";
            if (seq !== clipRequest) return;
            if (method === "inboxNote") return clipMessage(message, result.id);
            $("clipFilter").value = "";
            drawClips(result);
            clipMessage(result.duplicate ? "Already in the inbox." : message);
        });
    }
    $("clipAdd").onsubmit = clipAction("inboxAdd", "Saved to the inbox.");
    $("clipInput").onkeydown = event => {
        if (event.key === "Enter" && (event.ctrlKey || event.metaKey)) {
            event.preventDefault();
            $("clipSave").click();
        }
    };
    $("clipRemove").onclick = clipAction("inboxDelete", "Removed. Undo is available for two minutes.");
    $("clipUndo").onclick = clipAction("inboxUndo", "Capture restored.");
    $("clipNote").onclick = clipAction("inboxNote", "Copied to Notes.");
    $("clipTask").onclick = () => {
        $("clipBoard").textContent = "Task for " + board.name;
        $("clipLabel").value = clips.current.task;
        $("clipActions").hidden = true;
        $("clipTaskForm").hidden = false;
        $("clipLabel").focus();
    };
    $("clipCancel").onclick = () => {
        $("clipTaskForm").hidden = true;
        $("clipActions").hidden = false;
    };
    $("clipTaskForm").onsubmit = action(async () => {
        await mutate("addTask", {label:$("clipLabel").value});
        $("clipCancel").click();
        clipMessage("Added to " + board.name + ".");
    });
    bridge.on("inbox", () => {
        dirty.add("inbox");
        if ($("captures").open && !pending && !document.hidden && $("clipTaskForm").hidden) readClips(clips?.current?.id);
        schedule();
    });

    // Coalesce invalidations from other tabs. Keep an editor pinned to the
    // revision it opened with so a delayed save can't undo someone else's edit.
    function schedule() {
        clearTimeout(refreshTimer);
        if (document.hidden || pending || document.querySelector("dialog[open]")) return;
        refreshTimer = setTimeout(() => {
            if (document.hidden || pending || document.querySelector("dialog[open]")) return;
            if (changed) open(board?.id).catch(failed);
            else for (const kind of dirty) source(kind);
        }, 80);
    }
    const timeCards = window.epochDashboardTime({ $, el, key, action, call, mutate, openDialog, empty, failed });
    const habits = window.epochDashboardActivity({ $, el, key, action, call, mutate, openDialog, failed, confirm });
    const focusOptions = window.epochFocusOptions({ $, key, action, call, mutate, openDialog });
    const browserCards = window.epochBrowserCards({ $, el, key, action, call, empty, failed });
    bridge.on("focus", () => { if (board) focusOptions.show(); });
    for (const button of document.querySelectorAll("[data-cancel]"))
        button.onclick = () => button.closest("dialog").close();
    for (const dialog of document.querySelectorAll("dialog")) dialog.onclose = () => {
        if (dialog.open) return;
        if (dialog === $("compose")) $("capture").reset();
        if (dialog === $("captures")) {
            clearTimeout(filterTimer);
            ++clipRequest;
            drawClips({total:0, items:[]});
            clips = undefined;
            $("clipLabel").value = "";
            $("clipFilter").value = "";
            clipMessage();
            setTitle();
            initialInbox = false;
            setAddress();
        }
        schedule();
    };
    bridge.on("changed", event => {
        if (event?.id === board?.id && event.revision === board.revision) return;
        changed = true;
        schedule();
    });
    bridge.on("source", kind => {
        if (browserCards.accepts(kind)) return browserCards.invalidate(kind);
        if (!sources.includes(kind)) return;
        dirty.add(kind);
        schedule();
    });
    document.addEventListener("visibilitychange", () => {
        if (document.hidden) {
            habits.suspend();
            browserCards.suspend();
            for (const id of [tickTimer, todayTimer, refreshTimer]) clearTimeout(id);
        } else {
            changed = true;
            if (board) { showDate(); tick(); browserCards.render(board); }
            if ($("captures").open && $("clipTaskForm").hidden && !pending) readClips(clips?.current?.id);
            schedule();
        }
    });
    open(launch.get("inbox") || launch.get("board") || initialBoard).then(async () => {
        if (initialInbox && board) showInbox();
        else if (launch.has("focus") && board) focusOptions.show();
        else if (launch.has("new") && board) {
            const draft = await call("takeDraft", { token:launch.get("new") });
            if (!document.querySelector("dialog[open]")) editLayout(true, draft.name);
        }
    }).catch(failed);
})();
