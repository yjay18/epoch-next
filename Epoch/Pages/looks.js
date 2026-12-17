/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("looks");
    const scheme = matchMedia("(prefers-color-scheme: dark)");
    let browserDark;
    const palette = [
        ["Original", null], ["Citrus", "#eb5d25"], ["Saffron", "#e7a222"], ["Olive", "#74964b"],
        ["Lagoon", "#15988c"], ["Cobalt", "#4b79e2"], ["Iris", "#9762cd"], ["Rose", "#d35679"],
    ];
    let state, look, mode, adjust, colors;
    let schedule, live, sample, timeTimer;
    let validSchedule = true;
    let version = 0;
    let saving = false;
    let pending = 0;
    let deletion;
    let removalRevision;

    function icon(id) {
        const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
        const use = document.createElementNS(svg.namespaceURI, "use");
        use.setAttribute("href", "#" + id);
        svg.setAttribute("aria-hidden", "true");
        svg.append(use);
        return svg;
    }

    async function call(name, data = {}) {
        const result = await bridge.call(name, { revision: state?.revision, ...data });
        if (!result?.ok) throw new Error(result?.message || "Looks unavailable");
        return result;
    }

    function message(text, id = "status") {
        $(id).textContent = text;
        $(id).hidden = !text;
    }

    function side() {
        if (mode === "schedule") return schedule[sample ?? live?.index]?.scheme || "light";
        return mode === "auto" ? ((browserDark ?? scheme.matches) ? "dark" : "light") : mode;
    }

    function same() {
        return look.id === state.selected && mode === state.mode &&
            (mode !== "schedule" || JSON.stringify(schedule) === JSON.stringify(state.schedule)) &&
            ["accent","tint","strength"].every(key => adjust[key] === look.adjust[key]);
    }

    function previewLook() {
        if (mode !== "schedule") return look;
        const key = schedule[sample ?? live?.index]?.look;
        return state.looks.find(option => option.id === key) || look;
    }

    function timePreview() {
        if (mode !== "schedule") return;
        const shown = sample ?? live?.index;
        for (const [i, row] of Array.from($("times").children).entries()) {
            row.classList.toggle("live", i === live?.index);
            row.querySelector(".peek").setAttribute("aria-pressed", String(shown === i));
        }
        $("now").hidden = sample == null;
        const at = sample == null ? "Now" : schedule[sample]?.at;
        $("time-preview").textContent = at ? at + " · " + previewLook().name : "";
    }

    function timeEdit(row) {
        sample = schedule.indexOf(row);
        validSchedule = false;
        timePreview();
        paint();
        preview();
    }

    function timeRows() {
        const rows = schedule.map((entry, i) => {
            const row = document.createElement("div");
            row.className = "time-row";
            const time = document.createElement("input");
            time.type = "time";
            time.setAttribute("aria-label", "Switch time " + (i + 1));
            time.value = entry.at;
            time.oninput = () => { entry.at = time.value; timeEdit(entry); };
            const style = document.createElement("select");
            style.setAttribute("aria-label", "Look " + (i + 1));
            style.add(new Option("Selected look", ""));
            for (const item of state.looks) style.add(new Option(item.name, item.id));
            style.value = entry.look || "";
            style.onchange = () => { entry.look = style.value || null; timeEdit(entry); };
            const tone = document.createElement("button");
            tone.className = "tone";
            const showTone = () => {
                const dark = entry.scheme === "dark";
                tone.replaceChildren(icon(dark ? "night" : "day"), document.createTextNode(dark ? "Dark" : "Light"));
                tone.title = dark ? "Switch to light" : "Switch to dark";
                tone.setAttribute("aria-label", tone.title + " for time " + (i + 1));
            };
            tone.onclick = () => {
                entry.scheme = entry.scheme === "dark" ? "light" : "dark";
                showTone();
                timeEdit(entry);
            };
            showTone();
            const peek = document.createElement("button");
            peek.className = "peek";
            peek.title = "Preview this time";
            peek.setAttribute("aria-label", peek.title + " " + (i + 1));
            peek.append(icon("window"));
            peek.onclick = () => { sample = i; timePreview(); paint(); };
            const remove = document.createElement("button");
            remove.title = "Remove time";
            remove.setAttribute("aria-label", remove.title + " " + (i + 1));
            remove.className = "plain erase";
            remove.append(icon("close"));
            remove.disabled = schedule.length === 1;
            remove.onclick = () => {
                schedule.splice(i, 1);
                sample = null;
                validSchedule = false;
                timeRows();
                preview();
            };
            row.append(time, style, tone, peek, remove);
            return row;
        });
        $("times").replaceChildren(...rows);
        $("addTime").disabled = schedule.length >= state.scheduleLimit;
        timePreview();
    }

    $("addTime").onclick = () => {
        const row = { at:"", look:null, scheme:"light" };
        schedule.push(row);
        timeRows();
        timeEdit(row);
        $("times").lastElementChild.querySelector("input").focus();
    };
    $("now").onclick = () => { sample = null; timePreview(); paint(); };

    function collection() {
        const focus = $("looks").contains(document.activeElement);
        const rail = $("looks");
        rail.replaceChildren();
        for (const item of state.looks) {
            const button = document.createElement("button");
            const tile = document.createElement("span");
            const label = document.createElement("span");
            button.dataset.id = item.id;
            button.setAttribute("aria-pressed", String(item.id === look.id));
            button.title = item.name;
            tile.className = "tile";
            tile.style.setProperty("--radius", item.radius + "px");
            const c = item.colors[side()];
            tile.style.setProperty("--surface", c.bg);
            tile.style.setProperty("--hills", c.fg);
            tile.style.setProperty("--sun", c.accent);
            tile.style.setProperty("--edge", c.edge);
            label.className = "label";
            label.textContent = item.name;
            button.append(tile, label);
            if (item.id === state.selected) {
                button.append(icon("check"));
                button.setAttribute("aria-label", item.name + ", applied");
            }
            button.onclick = () => {
                if (look.id !== item.id) choose(item);
            };
            rail.append(button);
        }
        const chosen = rail.querySelector("[aria-pressed=true]");
        if (focus) chosen.focus({ preventScroll:true });
        chosen.scrollIntoView({ block:"nearest", inline:"nearest" });
    }

    function swatches(key) {
        const row = $(key + "s");
        for (const [label, value] of palette) {
            const swatch = document.createElement("button");
            swatch.title = label + " " + key;
            swatch.setAttribute("aria-label", swatch.title);
            if (value) swatch.style.setProperty("--swatch", value);
            else swatch.className = "original";
            swatch.onclick = () => setColor(key, value);
            row.append(swatch);
        }
        const label = document.createElement("label");
        label.title = "Custom " + key;
        const input = document.createElement("input");
        input.type = "color";
        input.setAttribute("aria-label", label.title);
        input.oninput = () => setColor(key, input.value);
        label.append(icon("pepper"), input);
        row.append(label);
    }

    function setColor(key, value) {
        adjust[key] = value;
        if (key === "tint") {
            if (!value) adjust.strength = 0;
            else if (!adjust.strength) adjust.strength = 8;
        }
        preview();
    }

    function controls() {
        $("schedule").hidden = mode !== "schedule";
        for (const row of document.querySelectorAll(".palette")) row.hidden = mode === "schedule";
        $("original").hidden = mode === "schedule";
        for (const button of $("mode").children)
            button.setAttribute("aria-pressed", String(button.value === mode));
        for (const key of ["accent","tint"]) {
            const row = $(key + "s");
            const active = palette.findIndex(entry => entry[1] === adjust[key]);
            palette.forEach((_, i) => row.children[i].setAttribute("aria-pressed", String(i === active)));
            const picker = row.lastElementChild;
            picker.classList.toggle("selected", active === -1);
            picker.style.setProperty("--swatch", active === -1 ? adjust[key] : "var(--paper)");
            picker.querySelector("input").value = adjust[key] ?? look.colors[side()][key];
        }
        $("strength").value = adjust.strength;
        $("amount").textContent = adjust.strength + "%";
        $("original").disabled = !adjust.tint && !adjust.accent && !adjust.strength;
        $("current").textContent = same() ? "Applied" : "Preview";
        $("apply").disabled = saving || same() || (mode === "schedule" && !validSchedule);
        $("apply").textContent = same() ? "Applied" : "Apply look";
    }

    function paint() {
        const scene = $("scene");
        const item = previewLook();
        const c = (item === look ? colors : item.colors)[side()];
        for (const [name, value] of Object.entries(c)) {
            if (typeof value === "string" && /^#[0-9a-f]{6}$/i.test(value))
                scene.style.setProperty("--preview-" + name, value);
        }
        scene.style.setProperty("--r", item.radius + "px");
        scene.dataset.mode = side();
    }

    function preview() {
        message("");
        clearTimeout(timeTimer);
        controls();
        const ticket = ++version;
        cancelAnimationFrame(pending);
        pending = requestAnimationFrame(async () => {
            pending = 0;
            try {
                const result = await call("preview", { id:look.id, adjust, mode, schedule });
                if (ticket !== version) return;
                colors = result.colors;
                if (mode === "schedule") {
                    validSchedule = true;
                    live = result.now;
                    message("", "time-error");
                    timePreview();
                    controls();
                    if (!document.hidden && live?.wake) timeTimer = setTimeout(preview, live.wake + 10);
                }
                paint();
            } catch (error) {
                if (ticket !== version) return;
                if (mode === "schedule") {
                    validSchedule = false;
                    controls();
                    message(error.message, "time-error");
                } else message(error.message);
            }
        });
    }

    function choose(item) {
        ++version;
        cancelAnimationFrame(pending);
        look = item;
        colors = item.colors;
        adjust = { ...look.adjust };
        $("name").textContent = look.name;
        $("name").title = look.name;
        $("remove").hidden = !look.custom;
        message("");
        collection();
        controls();
        paint();
        if (mode === "schedule") { timeRows(); preview(); }
    }

    function editor(next, selected = next.selected) {
        state = next;
        mode = next.mode;
        clearTimeout(timeTimer);
        schedule = next.schedule.map(row => ({...row}));
        live = next.now;
        sample = null;
        validSchedule = true;
        message("", "time-error");
        $("workspace").hidden = false;
        $("undo").hidden = !next.undo;
        $("reset").hidden = !next.selected;
        $("import").disabled = false;
        choose(next.looks.find(item => item.id === selected) || next.looks[0]);
    }

    async function save(name, data = {}) {
        if (saving || !state) return;
        saving = true;
        $("apply").disabled = true;
        $("install").disabled = true;
        try {
            const next = await call(name, data);
            const added = name === "install" && next.looks.find(item => !state.looks.some(old => old.id === item.id));
            if (name === "install") {
                $("importer").close();
                $("tokens").value = "";
                $("importName").value = "";
            }
            if (name === "remove") $("removeDialog").close();
            editor(next, added ? added.id : next.selected);
        } catch (error) {
            if (name === "remove") $("removeDialog").close();
            message(error.message, name === "install" ? "error" : "status");
        } finally {
            saving = false;
            $("install").disabled = false;
            controls();
        }
    }

    async function refresh() {
        const before = state;
        try {
            const next = await call("get");
            if (before === state) editor(next);
        } catch (error) { message(error.message); }
    }

    for (const button of $("mode").children) button.onclick = () => {
        mode = button.value;
        sample = null;
        if (mode === "schedule") timeRows();
        collection();
        controls();
        paint();
        preview();
    };
    scheme.addEventListener("change", () => {
        if (mode === "auto") { collection(); controls(); paint(); }
    });
    bridge.on("scheme", dark => {
        browserDark = dark;
        if (mode === "auto") { collection(); controls(); paint(); }
        if (mode === "schedule" && !saving && !document.hidden) preview();
    });
    document.addEventListener("visibilitychange", () => {
        clearTimeout(timeTimer);
        if (!document.hidden && mode === "schedule") preview();
    });
    swatches("accent");
    swatches("tint");
    $("strength").oninput = () => {
        adjust.strength = +$("strength").value;
        if (adjust.strength && !adjust.tint) adjust.tint = adjust.accent || look.colors[side()].accent;
        preview();
    };
    $("original").onclick = () => {
        adjust = { accent:null, tint:null, strength:0 };
        preview();
    };
    $("apply").onclick = () => save("apply", { id:look.id, adjust, mode, schedule });
    $("reset").onclick = () => save("reset");
    $("undo").onclick = () => save("undo");
    $("import").onclick = () => {
        message("", "error");
        $("importer").showModal();
        $("importName").focus();
    };
    $("cancelImport").onclick = () => $("importer").close();
    $("install").onclick = () => save("install", { name:$("importName").value.trim(), tokens:$("tokens").value });
    $("remove").onclick = () => {
        deletion = look.id;
        removalRevision = state.revision;
        $("removeInfo").textContent = deletion === state.selected
            ? "Removing “" + look.name + "” restores your browser’s default appearance."
            : "“" + look.name + "” will be removed from this profile.";
        $("removeDialog").showModal();
        $("keep").focus();
    };
    $("keep").onclick = () => $("removeDialog").close();
    $("confirm").onclick = () => save("remove", { id:deletion, revision:removalRevision });
    bridge.on("changed", data => {
        if (data.revision !== state?.revision) refresh();
    });
    refresh();
})();
