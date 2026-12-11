/*
 * Copyright (c) 2026-present, the Dot developers.
 */
(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = dot.scoped("dashboard");
    const names = { tasks:"Tasks", focus:"Focus", notes:"Notes", reading:"Reading list", links:"Quick links", spaces:"Spaces" };
    const colors = { coral:"#e67756", amber:"#e0a653", moss:"#669677", blue:"#6a98c3", violet:"#937cc4", rose:"#d67994" };
    const day = new Intl.DateTimeFormat(undefined, { weekday:"long", day:"numeric", month:"long" });
    const short = new Intl.DateTimeFormat(undefined, { month:"short", day:"numeric" });
    const sources = ["spaces", "reading", "notes"];
    const dirty = new Set(sources);
    const versions = {};
    let state, board, scene, layoutKey, composing, deleting, config, pending = false;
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
        todayTimer = setTimeout(showDate, midnight - now + 100);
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
    async function source(kind) {
        if (!board?.widgets.includes(kind) || document.hidden) return;
        dirty.delete(kind);
        const seq = versions[kind] = (versions[kind] || 0) + 1;
        const list = $(kind + "List");
        try {
            const result = await call(kind);
            if (versions[kind] !== seq) return;
            const rows = result.items.slice(0,4).map(item => {
                if (kind === "reading") return row(item.title, item.host, "about:reading-list?id=" + encodeURIComponent(item.id));
                if (kind === "notes") return row(item.title, short.format(new Date(item.at)), "about:notes?id=" + encodeURIComponent(item.id));
                const link = row(item.name, item.count + (item.count === 1 ? " tab" : " tabs"), "about:spaces?id=" + encodeURIComponent(item.id));
                const mark = el("span","bullet");
                mark.style.backgroundColor = colors[item.color];
                link.prepend(mark);
                return link;
            });
            if (kind === "reading") $("unread").textContent = result.total ? result.total + " unread" : "";
            if (!rows.length) rows.push(kind === "notes"
                ? empty("Capture an idea for later.", "Write a note", () => compose("note"))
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
        document.title = board.name + " · Dashboard";
        $("banner").hidden = false;
        $("create").disabled = data.full;
        $("customise").disabled = false;
        $("title").textContent = $("title").title = board.name;
        if (switched) {
            $("task").value = "";
            try {
                const url = new URL(location.href);
                url.searchParams.set("id",board.id);
                history.replaceState(null,"",url);
            } catch {}
        }
        $("boards").replaceChildren(...data.boards.map(item => {
            const button = el("button","",item.name);
            button.dataset.id = item.id;
            button.title = item.name;
            button.setAttribute("aria-current",String(item.id === board.id));
            button.onclick = action(() => open(item.id));
            return button;
        }));
        if (switched) $("boards").querySelector("[aria-current=true]")?.scrollIntoView({block:"nearest", inline:"nearest"});
        for (const id of data.widgets) $(id).hidden = !board.widgets.includes(id);
        if (config !== board.widgets.join(",")) {
            config = board.widgets.join(",");
            for (const id of board.widgets) $("widgets").append($(id));
        }
        $("duration").replaceChildren(...data.durations.map(minutes => {
            const option = el("option", "", minutes + " min");
            option.value = minutes;
            return option;
        }));
        $("duration").value = board.timer.minutes;
        showDate();
        paintTasks();
        paintLinks();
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
    function editLayout(create) {
        layoutKey = key();
        $("layoutTitle").textContent = create ? "New dashboard" : "Edit layout";
        $("layoutFields").hidden = create;
        $("remove").hidden = create || !board.removable;
        $("save").textContent = create ? "Create" : "Save";
        $("name").value = create ? "" : board.name;
        selectScene(board.scene);
        const order = $("order");
        order.replaceChildren();
        if (!create) {
            const all = new Set([...board.widgets, ...state.widgets]);
            for (const widget of all) {
                const choice = el("div", "choice");
                const enabled = el("input");
                enabled.type = "checkbox";
                enabled.checked = board.widgets.includes(widget);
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
        $("name").focus();
    }
    $("create").onclick = () => editLayout(true);
    $("customise").onclick = () => editLayout(false);
    $("arrange").onsubmit = action(async () => {
        const fields = { name:$("name").value, scene };
        const create = $("layoutFields").hidden;
        if (!create) fields.widgets = [...$("order").querySelectorAll("input:checked")].map(box => box.value);
        await mutate(create ? "create" : "layout", fields, layoutKey);
        $("layout").close();
    });
    $("remove").onclick = () => {
        $("layout").close();
        confirm("remove", {}, "Delete “" + board.name + "”?", "This deletes this dashboard’s tasks, links and timer. Your notes, articles and Spaces stay in their libraries.", "Delete", layoutKey);
    };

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
    for (const button of document.querySelectorAll("[data-cancel]"))
        button.onclick = () => button.closest("dialog").close();
    for (const dialog of document.querySelectorAll("dialog")) dialog.onclose = () => {
        if (dialog === $("compose")) $("capture").reset();
        schedule();
    };
    bridge.on("changed", event => {
        if (event?.id === board?.id && event.revision === board.revision) return;
        changed = true;
        schedule();
    });
    bridge.on("source", kind => {
        if (!sources.includes(kind)) return;
        dirty.add(kind);
        schedule();
    });
    document.addEventListener("visibilitychange", () => {
        if (document.hidden) {
            for (const id of [tickTimer, todayTimer, refreshTimer]) clearTimeout(id);
        } else {
            changed = true;
            if (board) { showDate(); tick(); }
            schedule();
        }
    });
    open(new URLSearchParams(location.search).get("id")).catch(failed);
})();
