/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const el = (tag, text, cls) => {
        const part = document.createElement(tag);
        if (text) part.textContent = text;
        if (cls) part.className = cls;
        return part;
    };
    const field = $("query");
    let section = "", start = true, serial = 0, pending, page = 0;
    let items = [];
    const size = 10;

    function chapter(title, count, value) {
        const chip = el("button", title);
        chip.append(el("small", String(count)));
        chip.dataset.section = value;
        chip.onclick = () => choose(value);
        $("groups").append(chip);
    }

    function choose(value, index = false) {
        start = index;
        section = value;
        field.value = "";
        refresh();
        if (innerWidth <= 720) field.scrollIntoView({block:"nearest"});
    }

    function row(info) {
        const block = el("article");
        const top = el("div", "", "title");
        top.append(el("code", info.command));
        if (info.shortcut) top.append(el("kbd", info.shortcut));
        top.append(el("span", info.section, "label"));
        block.append(top);
        const title = el("h3", info.title);
        block.append(title, el("p", info.hint));
        if (info.example || info.aliases.length || info.url) {
            const foot = el("div", "", "related");
            if (info.example) foot.append(el("span", "Try"), el("code", info.example));
            if (info.aliases.length) {
                foot.append(el("span", "Also"));
                for (const alias of info.aliases) foot.append(el("code", alias));
            }
            if (info.url) {
                const link = el("a", "Open");
                link.ariaLabel = "Open " + info.title;
                link.href = info.url;
                link.append($("tour").querySelector("svg").cloneNode(true));
                foot.append(link);
            }
            block.append(foot);
        }
        return block;
    }

    function paint() {
        $("walkthroughs").hidden = !start;
        $("list").hidden = start;
        $("start").setAttribute("aria-pressed", String(start));
        for (const chip of $("groups").children)
            chip.setAttribute("aria-pressed", String(!start && chip.dataset.section === section));
        if (start) return;
        $("topic").textContent = field.value.trim() ? "Search results" : section || "All commands";
        $("matches").textContent = items.length + (items.length === 1 ? " command" : " commands");
        $("empty").hidden = items.length > 0;
        $("rows").replaceChildren(...items.slice(page * size, (page + 1) * size).map(row));
        $("paging").hidden = items.length <= size;
        $("before").disabled = page === 0;
        $("after").disabled = (page + 1) * size >= items.length;
        $("page").textContent = (page + 1) + " / " + Math.ceil(items.length / size);
    }

    function change(next) {
        page = next;
        paint();
        $("list").scrollIntoView({block:"start"});
        $("topic").focus({preventScroll:true});
    }

    async function update(id) {
        try {
            const result = await epoch.invoke("bar:guide", {section,query:field.value});
            if (id !== serial) return;
            if (!$("groups").childElementCount) {
                chapter("All commands", result.total, "");
                for (const [section,count] of result.groups) chapter(section, count, section);
                for (const key of document.querySelectorAll(".modifier")) key.textContent = result.modifier;
                $("private").hidden = !result.private;
                if (result.private) {
                    start = false;
                    $("start").hidden = true;
                    $("walkthroughs").replaceChildren();
                }
            }
            page = 0;
            items = result.rows;
            $("error").hidden = true;
            paint();
        } catch (reason) {
            if (id !== serial) return;
            $("error").hidden = false;
            $("error").textContent = reason.message || "Couldn’t open the guide.";
        }
    }

    function refresh(typing = false) {
        const id = ++serial;
        clearTimeout(pending);
        $("clear").hidden = !field.value;
        $("slash").hidden = !!field.value;
        if (typing) pending = setTimeout(() => update(id), 60);
        else return update(id);
    }
    $("start").onclick = () => choose("", true);
    $("clear").onclick = () => { choose(""); field.focus(); };
    $("reset").onclick = () => { choose(""); field.focus(); };
    $("before").onclick = () => change(page - 1);
    $("after").onclick = () => change(page + 1);
    $("topic").tabIndex = -1;
    field.oninput = () => {
        start = false;
        section = "";
        refresh(true);
    };
    document.addEventListener("keydown", event => {
        if (event.ctrlKey || event.altKey || event.metaKey || event.isComposing || event.defaultPrevented) return;
        if (event.key === "/" && document.activeElement !== field) {
            event.preventDefault();
            field.focus();
            field.select();
        } else if (event.key === "Escape" && document.activeElement === field) {
            if (field.value) $("clear").click();
            else field.blur();
        }
    });

    Promise.all([epoch.invoke("hello"), refresh()]).then(([message]) => {
        $("answer").textContent = message;
        field.disabled = false;
        document.title = "Epoch Next field guide";
    }).catch(() => {
        $("error").textContent = "Couldn’t reach the local guide. Reload this page to try again.";
        $("error").hidden = false;
    });
})();
