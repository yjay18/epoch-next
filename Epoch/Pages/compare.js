/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("compare");
    const device = epoch.isMac ? "this Mac" : "this computer";
    $("introLocalText").textContent = "Text stays on " + device + " unless you share it.";
    $("localText").textContent = "Compared on " + device;
    let pick, report, busy = "", version = 0, messageTimer, expiry;
    let chosen = new Set();
    function el(tag, name, text) {
        const node = document.createElement(tag);
        if (name) node.className = name;
        if (text != null) node.textContent = text;
        return node;
    }
    function link(url, name) {
        const a = el("a",name);
        a.href = url;
        a.target = "_blank";
        a.rel = "noopener noreferrer";
        a.title = url;
        const svg = document.createElementNS("http://www.w3.org/2000/svg","svg");
        const use = document.createElementNS(svg.namespaceURI,"use");
        use.setAttribute("href","#arrow");
        svg.setAttribute("aria-hidden","true");
        svg.append(use);
        a.append(svg);
        return a;
    }
    function toast(message, note) {
        clearTimeout(messageTimer);
        $("notice").textContent = message;
        $("notice").hidden = false;
        if (note) {
            const a = el("a","","Open note");
            a.href = "about:notes?id=" + encodeURIComponent(note);
            a.target = "_blank";
            a.rel = "noopener";
            $("notice").append(a);
        }
        messageTimer = setTimeout(() => $("notice").hidden = true, 4600);
    }
    function fail(error) {
        const message = error?.message || "Comparison unavailable";
        if ($("picker").open) {
            $("feedback").textContent = message;
            $("feedback").hidden = false;
        } else toast(message);
    }
    function keep() {
        return [...$("columnsView").querySelectorAll("input:checked")].map(c => c.value);
    }
    function controls() {
        for (const id of ["refresh","filter","topic","begin","choose","all","clear","find","query","reset"])
            $(id).disabled = !!busy;
        $("cancel").textContent = busy === "begin" ? "Stop" : "Cancel";
        if (pick) {
            const n = chosen.size;
            for (const box of $("choices").querySelectorAll("input"))
                box.disabled = !!busy || (!box.checked && n >= pick.limit);
            $("run").disabled = !!busy || n < 2;
            if (busy !== "begin") $("count").textContent = n + " of " + pick.limit + " selected";
        }
        if (!report) return;
        const boxes = $("columnsView").querySelectorAll("input");
        const n = keep().length;
        const tabs = [...$("columnsView").children].filter(col => col.querySelector(":checked")).length;
        $("summary").textContent = n + " of " + boxes.length + " passages selected";
        $("all").textContent = n === boxes.length ? "Deselect all" : "Select all";
        $("all").disabled = !!busy || !boxes.length;
        $("reset").hidden = !report.topic;
        $("note").disabled = !!busy || !n;
        $("note").classList.toggle("primary", !report.enabled);
        $("chat").hidden = !report.enabled;
        $("chat").disabled = !!busy || tabs < 2;
        $("chat").title = tabs < 2 ? "Select passages from two or more tabs" : "Review your selection before sending";
        $("localText").textContent = report.enabled ? "Nothing sent · Review before sharing" : "Compared on " + device;
    }
    async function call(method, fields = {}) {
        const result = await bridge.call(method, fields);
        if (!result?.ok) throw new Error(result?.message || "Comparison unavailable");
        return result;
    }
    function act(method, input, success) {
        return async event => {
            event?.preventDefault();
            if (busy) return;
            const seq = ++version;
            busy = method;
            $("feedback").hidden = true;
            const fields = input();
            controls();
            try {
                const data = await call(method, fields);
                if (seq === version) {
                    success(data);
                    clearTimeout(expiry);
                    expiry = setTimeout(() => clear(true), 600000);
                }
            } catch (error) {
                if (seq === version) fail(error);
            } finally {
                if (seq === version) {
                    busy = "";
                    controls();
                }
            }
        };
    }

    function filterTabs() {
        const query = $("filter").value.trim().toLowerCase();
        const matches = pick.entries.filter(item => (item.title + " " + item.host).toLowerCase().includes(query));
        const rows = matches.map(tab => {
            const label = el("label","option");
            const box = el("input");
            box.type = "checkbox";
            box.value = tab.id;
            box.checked = chosen.has(tab.id);
            box.onchange = () => {
                if (box.checked) chosen.add(tab.id);
                else chosen.delete(tab.id);
                controls();
            };
            const text = el("span");
            text.title = tab.title;
            text.append(el("strong","",tab.title),el("small","",tab.host));
            label.append(box,text);
            return label;
        });
        if (!rows.length) rows.push(el("div","empty",query ? "No titles or sites matched" : "Open two web pages, then refresh this list."));
        $("choices").replaceChildren(...rows);
        controls();
    }
    function showPicker(data) {
        pick = data;
        chosen = new Set(pick.entries.filter(entry => entry.checked).map(entry => entry.id));
        $("filter").value = "";
        $("topic").value = report?.topic || "";
        $("omitted").textContent = pick.omitted ? "Left out " + pick.omitted + " sleeping, internal or restricted " + (pick.omitted === 1 ? "tab." : "tabs.") : "";
        filterTabs();
        if (!$("picker").open) $("picker").showModal();
    }
    const choose = act("list", () => ({}), showPicker);
    $("begin").onclick = $("choose").onclick = $("refresh").onclick = choose;
    $("filter").oninput = filterTabs;
    function cancel() {
        if (busy === "begin") call("cancel").catch(() => {});
        ++version;
        busy = "";
        pick = null;
        chosen.clear();
        $("choices").replaceChildren();
        $("picker").close();
        controls();
    }
    $("cancel").onclick = cancel;
    $("picker").oncancel = event => { event.preventDefault(); cancel(); };
    $("pick").onsubmit = act("begin", () => ({pick:pick.pick, keep:[...chosen], topic:$("topic").value}), data => {
        $("picker").close();
        $("choices").replaceChildren();
        pick = null;
        chosen.clear();
        showReport(data);
    });
    bridge.on("progress", step => {
        if (busy === "begin") $("count").textContent = "Reading " + (step.done + 1) + " of " + step.total;
    });
    bridge.on("enabled", enabled => {
        if (!report) return;
        report.enabled = enabled;
        controls();
    });

    function quotation(snippet, number) {
        const body = el("section","snippet");
        const caption = el("div","caption");
        const use = el("label","pickText");
        const box = el("input");
        box.type = "checkbox";
        box.checked = true;
        box.value = snippet.id;
        box.setAttribute("aria-label","Include passage " + number);
        const label = el("span","","Included");
        box.onchange = () => {
            label.textContent = box.checked ? "Included" : "Include";
            controls();
        };
        use.append(box,label);
        const source = link(snippet.link,"");
        source.prepend("Source");
        caption.append(use,source);
        const passage = el("p");
        let pos = 0;
        for (const [offset,length] of snippet.ranges) {
            passage.append(snippet.text.slice(pos,offset), el("mark","",snippet.text.slice(offset,offset+length)));
            pos = offset + length;
        }
        passage.append(snippet.text.slice(pos));
        body.append(caption,passage);
        return body;
    }
    function column(src,index) {
        const article = el("article");
        const head = link(src.url,"site");
        head.prepend(el("b","",String(index + 1).padStart(2,"0")),el("span","",src.host));
        const title = el("h3","",src.title);
        title.title = src.title;
        const n = src.snippets.length;
        const detail = n + (n === 1 ? " passage" : " passages") + (src.partial ? " · Partial page" : "");
        article.append(head,title,el("p","detail",detail));
        if (!n) article.append(el("div","empty","No matching words on this page"));
        src.snippets.forEach((snippet,i) => article.append(quotation(snippet, (index+1) + "." + (i+1))));
        return article;
    }
    function showReport(data) {
        report = data;
        $("welcome").hidden = true;
        $("actions").hidden = $("results").hidden = false;
        $("query").value = report.topic;
        $("columnsView").style.setProperty("--count",String(data.sources.length));
        $("results").style.setProperty("--wide", Math.min(1600,540*data.sources.length) + "px");
        $("columnsView").replaceChildren(...data.sources.map(column));
        window.scrollTo(0,0);
    }
    $("refine").onsubmit = act("find", () => ({revision:report.revision,topic:$("query").value}), showReport);
    $("reset").onclick = act("find", () => ({revision:report.revision,topic:""}), showReport);
    $("all").onclick = () => {
        const boxes = $("columnsView").querySelectorAll("input");
        const checked = keep().length !== boxes.length;
        for (const box of boxes) {
            box.checked = checked;
            box.nextElementSibling.textContent = checked ? "Included" : "Include";
        }
        controls();
    };
    const selection = () => ({revision:report.revision,keep:keep()});
    $("note").onclick = act("note",selection,data => toast("Saved to Notes",data.id));
    $("chat").onclick = act("chat",selection,() => {});
    function clear(expired = false) {
        clearTimeout(expiry);
        cancel();
        report = null;
        $("columnsView").replaceChildren();
        $("query").value = $("filter").value = $("topic").value = "";
        $("feedback").textContent = $("notice").textContent = "";
        $("notice").hidden = true;
        $("welcome").hidden = false;
        $("actions").hidden = $("results").hidden = true;
        call("clear").catch(() => {});
        if (expired) toast("Comparison cleared after 10 minutes of inactivity");
    }
    $("clear").onclick = () => clear();
    document.addEventListener("visibilitychange", () => {
        if (document.hidden && busy === "begin") cancel();
    });
    call("status").then(({offer}) => {
        $("welcome").hidden = false;
        if (offer?.ok) {
            showPicker(offer);
            expiry = setTimeout(() => clear(true), 600000);
        }
        else if (offer) toast(offer.message || "Choose the pages to compare.");
    }).catch(error => {
        $("error").textContent = error.message;
        $("error").hidden = false;
    });
})();
