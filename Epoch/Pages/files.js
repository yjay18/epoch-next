/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("lab");
    const call = (op, fields = {}) => bridge.call(op, fields);
    const el = (tag, cls, text) => {
        const node = document.createElement(tag);
        if (cls) node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    };
    const icon = name => {
        const svg = document.createElementNS("http://www.w3.org/2000/svg","svg");
        const use = document.createElementNS(svg.namespaceURI,"use");
        svg.setAttribute("class",name);
        svg.setAttribute("aria-hidden","true");
        use.setAttribute("href","#" + name);
        svg.append(use);
        return svg;
    };
    const opt = (value, label) => {
        const node = el("option","",label);
        node.value = value;
        return node;
    };
    const size = n => n >= 1048576 ? (n / 1048576).toFixed(1) + " MiB" : n >= 1024 ? (n / 1024).toFixed(1) + " KiB" : n + " B";
    const format = new Intl.NumberFormat();
    const num = n => format.format(n);
    const launch = new URLSearchParams(location.hash.slice(1));
    const key = () => ({ id: current.file.id, rev: current.file.rev });
    const address = () => current ? "file=" + current.file.id + (selectedPin ? "&view=" + selectedPin : "") : "";
    const dirty = () => !$("editor").hidden && $("content").value !== original;
    const browsing = active => $("workspace").classList.toggle("browsing", active);
    const currentFolder = () => $("folders").value || "Main";
    let library, current, analysis, selectedPin = "", initialTask = "", original = "";
    let trash = false, busy = false, invalidated = false, sort = null, desc = false, line = false;
    let serial = 0, listSerial = 0, querySerial = 0, filterTimer, noticeTimer, refreshTimer, commit;
    function setAddress() {
        const target = address();
        const hash = target ? "#" + target : "";
        if (location.hash !== hash) {
            try { history.replaceState(null, "", "about:files" + hash); } catch {}
        }
    }
    function title() {
        const name = current?.file.name || "Data Lab";
        $("fileName").textContent = $("fileName").title = name;
        $("fileInfo").textContent = current ? [current.file.folder, size(current.file.size),
            dirty() ? "Unsaved" : current.file.trashed ? "Trash" : (current.file.pinned ? current.file.pinned + " pinned" : "")].filter(Boolean).join("  ·  ") : "Local files in this profile";
        document.title = (dirty() ? "• " : "") + name + " · Files";
    }
    function notice(text, board) {
        clearTimeout(noticeTimer);
        const box = $("notice");
        box.textContent = text;
        if (board) {
            const link = el("a","","Open dashboard");
            link.href = "about:dashboard?id=" + encodeURIComponent(board);
            link.rel = "noopener";
            link.target = "_blank";
            box.append(link);
        }
        box.hidden = false;
        noticeTimer = setTimeout(() => box.hidden = true, 5200);
    }
    function failed(error) {
        const text = error?.message || "Files is unavailable.";
        if ($("dialog").open) {
            $("problem").textContent = text;
            $("problem").hidden = false;
        } else notice(text);
    }
    function action(fn) {
        return event => {
            event?.preventDefault();
            if (busy) return;
            Promise.resolve().then(() => fn(event)).catch(failed);
        };
    }
    function menu(open) {
        $("more").setAttribute("aria-expanded",String(open));
        $("options").hidden = !open;
    }
    function show(section) {
        menu(false);
        for (const pane of $("body").children) pane.hidden = pane.id !== section;
        $("body").scrollTop = 0;
        $("fileActions").hidden = !current || current.file.trashed || section === "editor";
        $("edit").hidden = Boolean(current?.file.image);
        $("pins").hidden = !current?.pins?.length;
        $("editing").hidden = section !== "editor";
        if (section !== "editor") {
            $("content").value = "";
            original = "";
        }
        if (section !== "textView") $("preview").textContent = "";
        if (section !== "imageView") $("image").removeAttribute("src");
        if (section !== "records") {
            clearTimeout(filterTimer);
            ++querySerial;
            $("rows").replaceChildren();
            $("head").replaceChildren();
            $("chart").replaceChildren();
        }
        title();
    }

    function drawLibrary() {
        $("trash").setAttribute("aria-pressed",String(trash));
        $("trashText").textContent = trash ? "Back to files" : "Trash";
        $("trashCount").textContent = trash ? "" : library.files.filter(f => f.trashed).length || "";
        const filter = $("search").value.trim().toLowerCase();
        const folder = $("folders").value;
        const files = library.files.filter(f => f.trashed === trash &&
            (!folder || f.folder === folder) && (!filter || (f.name + " " + f.folder).toLowerCase().includes(filter)));
        $("fileCount").textContent = num(files.length);
        const items = files.map(file => {
            const item = el("button");
            item.dataset.id = file.id;
            item.title = file.folder + " / " + file.name;
            item.setAttribute("aria-current",String(current?.file.id === file.id));
            const type = file.image ? "photo" : ["csv","tsv","json"].includes(file.kind) ? "sheet" : "file";
            const label = el("span","label");
            label.append(el("strong","",file.name), el("small","",file.folder + " · " + size(file.size)));
            item.append(icon(type),label);
            if (file.pinned) item.append(icon("pin"));
            item.onclick = action(() => leaving(() => open(file)));
            return item;
        });
        if (!items.length) items.push(el("p","", filter || folder ? "No files match." : trash ? "Trash is empty." : "No files yet."));
        if (library.unreadable) items.push(el("p","", num(library.unreadable) + " unreadable files left in place."));
        $("fileList").replaceChildren(...items);
        $("usage").textContent = size(library.bytes) + " of " + size(library.limit).replace(".0 "," ") + " in this profile";
        $("used").style.width = (100 * library.bytes / library.limit) + "%";
    }
    function outdated() {
        const update = library.files.find(f => f.id === current?.file.id);
        const changed = Boolean(current && update?.rev !== current.file.rev);
        $("stale").hidden = !changed;
        $("staleMessage").textContent = !update ? "This file was removed. You can still save a copy of your edits." :
            dirty() ? "This file changed elsewhere. Save your changes as a copy." : "This file changed in another tab.";
        $("reload").hidden = !update;
        $("save").disabled = changed || !dirty() || busy;
    }
    async function refresh() {
        const token = ++listSerial;
        invalidated = false;
        const next = await call("list");
        if (token !== listSerial) return;
        library = next;
        const previous = $("folders").value;
        const folders = [...new Set(library.files.filter(f => f.trashed === trash).map(f => f.folder))].sort();
        $("folders").replaceChildren(opt("",trash ? "All in Trash" : "All folders"), ...folders.map(name => opt(name,name)));
        if (folders.includes(previous)) $("folders").value = previous;
        drawLibrary();
        outdated();
    }
    function scheduleRefresh() {
        invalidated = true;
        clearTimeout(refreshTimer);
        if (busy || document.hidden) return;
        refreshTimer = setTimeout(() => {
            if (invalidated && !busy && !document.hidden) refresh().catch(failed);
        }, 90);
    }
    bridge.on("changed",scheduleRefresh);
    document.addEventListener("visibilitychange",() => { if (!document.hidden && invalidated) scheduleRefresh(); });

    function welcome() {
        ++serial;
        current = analysis = undefined;
        selectedPin = "";
        $("stale").hidden = true;
        $("pending").textContent = initialTask;
        $("pending").hidden = !initialTask;
        $("welcomeTitle").textContent = initialTask ? "Choose a table" : "Explore a table";
        $("intro").textContent = initialTask ? "Open a file or import a copy to run this calculation in the browser." :
            "Open a CSV, TSV or JSON file to sort rows, calculate totals and pin a chart to a dashboard.";
        show("welcome");
        drawLibrary();
        setAddress();
    }
    async function open(file, pin = "", recipe) {
        const token = ++serial;
        clearTimeout(filterTimer);
        ++querySerial;
        const result = file.trashed ? {file} : await call("open",{ id:file.id, rev:file.rev, task:initialTask });
        if (token !== serial) return;
        browsing(false);
        current = result;
        analysis = undefined;
        selectedPin = "";
        sort = null;
        desc = false;
        if (file.trashed) {
            $("deleted").textContent = file.name;
            $("deletedInfo").textContent = "Restore to " + file.folder + " to open the file and show any pinned charts again.";
            show("binView");
        } else if (result.image) {
            $("image").src = result.image;
            $("image").alt = file.name;
            show("imageView");
        } else if (result.schema) {
            $("task").value = initialTask;
            initialTask = "";
            setup();
            show("records");
            renderResult(result.analysis);
            const saved = result.pins.find(item => item.id === pin);
            if (saved) await applyPin(saved);
            else if (recipe) {
                try { await query(0,recipe); } catch { notice("The previous columns changed. Showing a new calculation."); }
            } else if (pin) notice("This pinned chart is no longer available.");
        } else {
            $("preview").textContent = result.text;
            $("issue").hidden = !result.issue;
            $("issue").textContent = result.issue || "";
            show("textView");
        }
        if (token !== serial) return;
        drawLibrary();
        outdated();
        setAddress();
    }


    function setup() {
        const columns = current.schema.columns;
        const numeric = columns.filter(c => c.numeric);
        $("measure").replaceChildren(...numeric.map(c => opt(c.name,c.name)));
        $("group").replaceChildren(opt("","No grouping"), ...columns.map(c => opt(c.name,c.name)));
        $("filter").value = "";
        for (const option of $("op").options) option.disabled = !numeric.length && option.value !== "count";
        $("task").placeholder = numeric.length ? "Try sum " + numeric[0].name + (columns.some(c => !c.numeric) ? " by " + columns.find(c => !c.numeric).name : "") : "Try count by " + columns[0].name;
        const header = el("tr");
        const index = el("th","","#");
        index.scope = "col";
        header.append(index);
        for (const col of columns) {
            const th = el("th",col.numeric ? "numeric" : "");
            th.scope = "col";
            const button = el("button","",col.name);
            button.title = "Sort by " + col.name;
            button.onclick = action(() => {
                if (sort === col.name && desc) { sort = null; desc = false; }
                else { desc = sort === col.name; sort = col.name; }
                return query();
            });
            th.append(button);
            header.append(th);
        }
        $("head").replaceChildren(header);
        $("tableScroll").scrollLeft = 0;
    }
    function controls(recipe) {
        $("op").value = recipe.op;
        $("measure").disabled = recipe.op === "count";
        if (recipe.measure) $("measure").value = recipe.measure;
        $("group").value = recipe.group || "";
        if ($("filter").value !== recipe.filter) $("filter").value = recipe.filter;
        line = recipe.line;
        $("lineMode").setAttribute("aria-pressed",String(line));
        $("barsMode").setAttribute("aria-pressed",String(!line));
        $("lineMode").disabled = $("barsMode").disabled = !recipe.group;
    }
    function selection() {
        return { op:$("op").value, measure:$("op").value === "count" ? null : $("measure").value,
            group:$("group").value || null, filter:$("filter").value, line };
    }
    function renderResult(data) {
        analysis = data;
        controls(data.recipe);
        const stats = data.stats;
        $("calculation").textContent = data.title;
        $("total").textContent = stats?.display || "—";
        $("total").classList.toggle("long",$("total").textContent.length > 10);
        const detail = [];
        if (stats) {
            detail.push(num(stats.matches) + (stats.matches === 1 ? " row" : " rows"));
            if (stats.missing) detail.push(num(stats.missing) + " missing");
            if (stats.groups > stats.points.length) detail.push((line ? "First " : "Top ") + stats.points.length + " of " + num(stats.groups));
            else if (stats.groups > 1) detail.push(num(stats.groups) + " groups");
            if (line && stats.groups > 1) detail.push("File order");
        }
        $("matches").textContent = detail.join(" · ");
        $("pinChart").disabled = !stats?.matches || stats.total == null;
        $("pinChart").title = selectedPin ? "Update pinned chart" : "Pin to dashboard";
        $("pinChart").setAttribute("aria-label",$("pinChart").title);
        $("pinChart").replaceChildren(icon("pin"),document.createTextNode($("pinChart").title));
        $("advice").textContent = data.warning || data.advice || "";
        $("advice").hidden = !$("advice").textContent;
        $("chart").parentElement.dataset.single = String(!stats?.points.length);
        epochDataChart.draw($("chart"),data);
        $("rowCount").textContent = num(data.count);
        current.schema.columns.forEach((c,i) => {
            const cell = $("head").firstElementChild.children[i+1];
            cell.setAttribute("aria-sort",sort !== c.name ? "none" : desc ? "descending" : "ascending");
            cell.firstElementChild.textContent = c.name + (sort !== c.name ? "" : desc ? " ↓" : " ↑");
        });
        const rows = data.rows.map(row => {
            const tr = el("tr");
            const label = el("td");
            const button = el("button","",num(row.index));
            button.setAttribute("aria-label","Inspect row " + row.index);
            label.append(button);
            tr.append(label);
            tr.onclick = action(() => details(row.index));
            for (const [index, cell] of row.cells.entries()) {
                const td = el("td",current.schema.columns[index].numeric ? "numeric" : "",cell);
                tr.append(td);
            }
            return tr;
        });
        $("rows").replaceChildren(...rows);
        $("tableScroll").scrollTop = 0;
        $("range").textContent = data.count ? num(data.start + 1) + "–" + num(data.start + data.rows.length) + " of " + num(data.count) + " rows" : "No rows match.";
        $("prev").disabled = !data.page;
        $("nextPage").disabled = data.page + 1 >= data.pages;
        $("tableScroll").setAttribute("aria-busy","false");
    }
    async function query(page = 0, recipe = selection(), task) {
        clearTimeout(filterTimer);
        const token = ++querySerial;
        $("pinChart").disabled = true;
        $("tableScroll").setAttribute("aria-busy","true");
        try {
            const result = task != null ? await call("calculate",{...key(),task}) :
                await call("query",{...key(),recipe,order:sort,desc,page});
            if (token === querySerial) renderResult(result);
        } catch (error) {
            if (token !== querySerial) return;
            $("tableScroll").setAttribute("aria-busy","false");
            throw error;
        }
    }
    async function details(index) {
        const token = serial;
        const result = await call("row",{...key(),index});
        if (token !== serial || $("dialog").open || $("records").hidden) return;
        const fields = result.cells.map((value,i) => {
            const block = el("div");
            block.append(el("small","",current.schema.columns[i].name), el("div","detail",value || "—"));
            return block;
        });
        dialog("Row " + num(index),current.file.name,fields);
    }
    $("command").onsubmit = action(() => {
        sort = null;
        desc = false;
        selectedPin = "";
        setAddress();
        return query(0,null,$("task").value);
    });
    function update() {
        $("task").value = "";
        return query();
    }
    for (const id of ["op","measure","group"]) $(id).onchange = action(update);
    $("lineMode").onclick = action(() => { line = true; return update(); });
    $("barsMode").onclick = action(() => { line = false; return update(); });
    $("filter").oninput = () => {
        ++querySerial;
        $("pinChart").disabled = true;
        clearTimeout(filterTimer);
        filterTimer = setTimeout(() => query().catch(failed),100);
    };
    $("prev").onclick = action(() => query(analysis.page - 1));
    $("nextPage").onclick = action(() => query(analysis.page + 1));

    function field(label, id, value, limit, choices) {
        const wrapper = el("label","",label);
        const input = el(choices ? "select" : "input");
        input.id = id;
        input.required = true;
        if (choices) input.replaceChildren(...choices);
        else { input.maxLength = limit; input.autocomplete = "off"; }
        input.value = value;
        wrapper.append(input);
        return wrapper;
    }
    function dialog(name, description, fields = [], label, fn, danger = false) {
        $("notice").hidden = true;
        menu(false);
        $("heading").textContent = name;
        $("description").textContent = description;
        $("description").hidden = !description;
        $("fields").replaceChildren(...fields);
        $("problem").hidden = true;
        $("confirm").hidden = !label;
        $("confirm").textContent = label || "";
        $("confirm").className = danger ? "danger outline" : "primary";
        $("cancel").textContent = label ? "Cancel" : "Done";
        commit = fn;
        if (!$("dialog").open) $("dialog").showModal();
        const focus = $("fields").querySelector("input,select");
        if (focus) { focus.focus(); if (focus.localName === "input") focus.select(); }
        else $("cancel").focus();
    }
    $("dialogForm").onsubmit = action(async () => {
        if (commit) await commit();
    });
    $("cancel").onclick = $("close").onclick = () => { if (!busy) $("dialog").close(); };
    $("dialog").oncancel = event => { if (busy) event.preventDefault(); };
    $("dialog").onclose = () => {
        if ($("dialog").open) return;
        commit = null;
        $("fields").replaceChildren();
    };
    function leaving(proceed) {
        if (!dirty()) return proceed();
        dialog("Discard unsaved edits?", "Changes to " + current.file.name + " will be lost.",[],"Discard",async () => {
            $("dialog").close();
            await proceed();
        },true);
    }
    function beginEdit(text) {
        $("notice").hidden = true;
        $("content").value = text;
        // A textarea normalizes line endings on entry. Comparing the displayed
        // text keeps opening and closing an editor from rewriting the source.
        original = $("content").value;
        $("editHint").textContent = current.pins.length ? "Saving updates pinned charts. Missing columns keep the last matching result." : "Save in this profile. Use Export to write a separate file.";
        show("editor");
        outdated();
        $("content").focus();
    }
    $("edit").onclick = action(async () => {
        const token = serial;
        const text = current.text ?? (await call("read",key())).text;
        if (token === serial && !$("dialog").open) beginEdit(text);
    });
    $("content").oninput = () => { title(); outdated(); };
    $("discard").onclick = $("reload").onclick = action(() => leaving(() => {
        const entry = library.files.find(f => f.id === current.file.id);
        return entry ? open(entry,selectedPin,analysis?.recipe) : welcome();
    }));
    window.addEventListener("beforeunload",event => {
        if (dirty()) { event.preventDefault(); event.returnValue = true; }
    });


    async function write(method, fields, success, recipe) {
        if (busy) return;
        busy = true;
        ++serial;
        ++querySerial;
        clearTimeout(filterTimer);
        $("confirm").disabled = true;
        $("content").readOnly = true;
        $("save").disabled = true;
        const previousPins = current?.pins || [];
        try {
            const result = await call(method,fields);
            if (result.cancelled) return;
            if ($("dialog").open) $("dialog").close();
            menu(false);
            if (method === "export") return notice("Copy exported.");
            if (method === "save" || method === "create") original = $("content").value;
            if (method !== "erase") {
                trash = method === "trash";
                $("search").value = "";
                if (fields.folder && fields.folder !== currentFolder()) $("folders").value = "";
            }
            await refresh();
            const file = library.files.find(f => f.id === result.file?.id);
            if (!file || method === "trash") {
                welcome();
                if (method === "trash") browsing(true);
            } else {
                await open(file, "", recipe);
                if (method === "create" && fields.text === "") beginEdit("");
                if (method === "pin") {
                    selectedPin = fields.pin || current.pins.find(item => !previousPins.some(p => p.id === item.id))?.id || "";
                    $("pinChart").replaceChildren(icon("pin"),document.createTextNode("Update pinned chart"));
                    $("pinChart").title = "Update pinned chart";
                    $("pinChart").setAttribute("aria-label",$("pinChart").title);
                    setAddress();
                }
            }
            if (result.warning || success) notice(result.warning || success,result.board);
        } finally {
            busy = false;
            $("confirm").disabled = false;
            $("content").readOnly = false;
            outdated();
            if (invalidated) scheduleRefresh();
        }
    }
    function fileDialog(action) {
        const rename = action === "rename";
        const copy = action === "copy";
        const existing = rename || copy;
        const defaultName = rename ? current.file.name : copy ? current.file.name.replace(/(\.[^.]+)$/, " copy$1") : "Untitled.md";
        const fields = [field("File name","nameInput",defaultName,96),field("Folder","folderInput",existing ? current.file.folder : currentFolder(),32)];
        dialog(rename ? "Rename or move" : copy ? "Save a copy" : "New file", rename ? "Choose an existing folder or type a new one." :
            "Use a text extension such as .md, .txt, .csv, .tsv or .json.",fields,rename ? "Apply" : copy ? "Save copy" : "Create",() => {
            const values = { name:$("nameInput").value, folder:$("folderInput").value };
            if (rename) return write("rename",{...key(),...values},"File updated.",analysis?.recipe);
            return write("create",{...values,text:copy ? $("content").value : ""},copy ? "Saved a separate copy." : "");
        });
    }
    $("new").onclick = action(() => leaving(() => fileDialog("new")));
    $("copy").onclick = action(() => fileDialog("copy"));
    $("rename").onclick = action(() => fileDialog("rename"));
    $("save").onclick = action(() => write("save",{...key(),text:$("content").value},"Saved.",analysis?.recipe));
    $("startImport").onclick = $("import").onclick = action(() => leaving(() => write("import",{folder:currentFolder()},"Imported a copy.")));
    $("export").onclick = action(() => write("export",key()));
    $("sample").onclick = action(() => {
        const found = library.files.find(f => !f.trashed && f.name === "Coastal trips.csv" && f.folder === currentFolder());
        return found ? open(found) : write("sample",{folder:currentFolder()});
    });
    $("remove").onclick = action(() => dialog("Move to Trash?",current.file.name + " and its pinned charts will be hidden until you restore the file.",[],"Move to Trash",
        () => write("trash",key(),"Moved to Trash."),true));
    $("restore").onclick = action(() => write("restore",key(),"File restored."));
    $("erase").onclick = action(() => dialog("Delete permanently?","Type the exact file name to remove “" + current.file.name + "” and all its pinned charts.",
        [field("File name","confirmName","",96)],"Delete forever",() => write("erase",{...key(),confirm:$("confirmName").value},"File deleted."),true));
    $("more").onclick = () => menu($("options").hidden);
    document.addEventListener("click",event => {
        if (!$("fileActions").contains(event.target)) menu(false);
    });
    $("search").oninput = $("folders").onchange = drawLibrary;
    $("showRail").onclick = () => browsing(true);
    $("hideRail").onclick = $("veil").onclick = () => browsing(false);
    $("trash").onclick = action(async () => {
        trash = !trash;
        $("search").value = $("folders").value = "";
        await refresh();
    });

    async function applyPin(pin) {
        selectedPin = pin.id;
        setAddress();
        if (pin.stale) {
            $("advice").hidden = false;
            $("advice").textContent = "The saved chart lost its columns, units or matching rows. Choose the replacement calculation below.";
            $("pinChart").replaceChildren(icon("pin"),document.createTextNode("Replace saved chart"));
            return;
        }
        await query(0,pin.recipe);
    }
    $("pins").onclick = action(() => {
        const rows = current.pins.map(pin => {
            const row = el("div","pinRow");
            const choose = el("button");
            choose.type = "button";
            choose.append(el("span","detailTitle",pin.label),el("small","",(pin.stale ? "Needs review · " : "") + pin.title + " · " + pin.stats.display));
            choose.onclick = action(async () => {
                $("dialog").close();
                if (!current.schema) return notice("Restore the table columns to reopen this chart.");
                await applyPin(pin);
            });
            const remove = el("button","icon");
            remove.type = "button";
            remove.setAttribute("aria-label","Unpin " + pin.label);
            remove.title = "Unpin chart";
            remove.append(icon("x"));
            remove.onclick = action(() => dialog("Unpin chart?", "“" + pin.label + "” will be removed from its dashboard. The source file stays here.",
                [],"Unpin",() => write("unpin",{...key(),pin:pin.id},"Chart removed.",analysis?.recipe),true));
            row.append(choose,remove);
            return row;
        });
        if (selectedPin) {
            const clear = el("button","outline","Start a separate chart");
            clear.type = "button";
            clear.onclick = () => {
                selectedPin = "";
                $("dialog").close();
                setAddress();
                if (analysis) renderResult(analysis);
            };
            rows.push(clear);
        }
        dialog("Pinned charts","Choose a saved view or remove its pin.",rows);
    });
    $("pinChart").onclick = action(async () => {
        const token = serial;
        const calculation = analysis;
        const { boards } = await call("boards");
        if (token !== serial || analysis !== calculation || $("records").hidden || $("dialog").open) return;
        const pin = current.pins.find(p => p.id === selectedPin);
        const board = boards.find(b => b.id === pin?.board) || boards[0];
        const suggested = calculation.title.replace(/[\\/:]/g," ").slice(0,64).replace(/[\uD800-\uDBFF]$/,"").trim();
        const fields = [field("Chart name","chartName",pin?.label || suggested,64),
            field("Dashboard","pinBoard",board.id,null,boards.map(b => opt(b.id,b.name)))];
        dialog(pin ? "Update pinned chart" : "Pin to dashboard",
            calculation.title + " · " + calculation.stats.display + (calculation.recipe.filter ? " · Filtered rows" : "") +
            ". Saving this file will refresh the chart.",fields,pin ? "Update" : "Pin chart",() => {
                const b = boards.find(b => b.id === $("pinBoard").value);
                return write("pin",{...key(),recipe:calculation.recipe,label:$("chartName").value,board:b.id,boardRev:b.revision,pin:pin?.id},
                    pin ? "Chart updated." : "Pinned to " + b.name + ".",calculation.recipe);
            });
    });
    document.addEventListener("keydown",event => {
        if ($("dialog").open) return;
        if (event.key === "Escape") { menu(false); browsing(false); }
        if ((event.metaKey || event.ctrlKey) && event.key.toLowerCase() === "s" && !$("editor").hidden) {
            event.preventDefault();
            if (!$("save").disabled) $("save").click();
        }
    });

    async function start() {
        let problem;
        if (launch.has("request")) {
            try { initialTask = (await call("takeDraft",{token:launch.get("request")})).task; }
            catch (e) { problem = e; }
        }
        await refresh();
        $("workspace").hidden = false;
        const file = library.files.find(f => f.id === launch.get("file"));
        if (file) {
            if (file.trashed) { trash = true; await refresh(); }
            try { await open(file,launch.get("view")); return; }
            catch (e) { problem = e; }
        }
        welcome();
        if (problem) failed(problem);
        else if (launch.has("file")) notice("This file is no longer available.");
    }
    start().catch(error => {
        $("workspace").hidden = true;
        $("unavailable").hidden = false;
        $("unavailable").textContent = error.message || "Files is unavailable.";
    });
})();
