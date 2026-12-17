/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const bridge = epoch.scoped("tour");
    const main = document.querySelector("main");
    const chapters = [...$("chapters").children];
    const areas = ["art", "commands", "reader", "compare", "finish"];
    let step = -1;
    let version = 0;
    let choice = null;
    let marked = false;
    let timer = 0;

    function text(tag, value) {
        const node = document.createElement(tag);
        node.textContent = value;
        return node;
    }

    function highlight(node, value, ranges) {
        let start = 0;
        for (const [at, length] of ranges) {
            node.append(value.slice(start, at), text("mark", value.slice(at, at + length)));
            start = at + length;
        }
        node.append(value.slice(start));
    }

    function commands(data) {
        const target = $("matches");
        target.replaceChildren();
        if (!data.rows.length) {
            const empty = text("p", "Try /read, /tabs or /split.");
            empty.className = "empty";
            target.append(empty);
        }
        for (const row of data.rows) {
            const button = document.createElement("button");
            button.setAttribute("aria-pressed", String(row.exact));
            button.append(text("span", row.title), text("code", row.command));
            button.onclick = () => {
                $("command").value = row.command;
                show(1, { query:row.command });
                $("command").focus();
                $("command").select();
            };
            target.append(button);
        }
        if (document.activeElement !== $("command")) $("command").value = data.query;
    }

    function reader(data) {
        const sample = $("sample");
        const scroll = sample.scrollTop;
        sample.replaceChildren(text("h2", data.title));
        data.blocks.forEach((block, index) => {
            const tag = block.kind === "quote" ? "blockquote" : block.kind === "heading" ? "h3" : "p";
            const node = document.createElement(tag);
            node.dataset.index = index;
            if (data.mark?.block === index)
                highlight(node, block.text, [[data.mark.start, data.mark.quote.length]]);
            else node.textContent = block.text;
            sample.append(node);
        });
        choice = null;
        marked = !!data.mark;
        $("markLabel").textContent = marked ? "Clear highlight" : "Try a highlight";
        $("saved").textContent = marked ? "Highlighted here. Your library is unchanged." : "Practice highlights disappear when you leave.";
        sample.scrollTop = scroll;
        const mark = sample.querySelector("mark");
        if (mark && (mark.getBoundingClientRect().top < sample.getBoundingClientRect().top ||
            mark.getBoundingClientRect().bottom > sample.getBoundingClientRect().bottom))
            mark.scrollIntoView({block:"nearest"});
    }

    document.addEventListener("selectionchange", () => {
        if (step !== 2) return;
        const selection = document.getSelection();
        if (!selection || selection.isCollapsed) return;
        const range = selection.getRangeAt(0);
        const block = range.startContainer.parentElement?.closest("[data-index]");
        if (block && $("sample").contains(block) && block.contains(range.endContainer)) {
            const quote = selection.toString().trim();
            const prefix = document.createRange();
            prefix.selectNodeContents(block);
            prefix.setEnd(range.startContainer, range.startOffset);
            choice = { quote, block:+block.dataset.index, start:prefix.toString().length + selection.toString().indexOf(quote) };
            $("markLabel").textContent = "Highlight";
        } else if ($("sample").contains(range.startContainer)) {
            choice = null;
            $("saved").textContent = "Choose a line within one paragraph.";
        }
    });
    $("mark").onclick = () => {
        const action = choice || (marked ? {} : {quote:"Morning light is gentle."});
        show(2, action);
    };
    for (const [name, style] of [["theme","paper"],["font","sans"]]) {
        $(name).onclick = () => {
            const active = $("sample").classList.toggle(style);
            $(name).setAttribute("aria-pressed", String(active));
        };
    }

    function compare(data) {
        if (document.activeElement !== $("topic")) $("topic").value = data.query;
        for (const button of document.querySelectorAll(".topics button"))
            button.setAttribute("aria-pressed", String(button.textContent.toLowerCase() === data.query.toLowerCase()));
        const columns = $("columns");
        columns.replaceChildren();
        for (const source of data.sources) {
            const article = document.createElement("article");
            const body = document.createElement("p");
            if (source.text) highlight(body, source.text, source.ranges);
            else { body.textContent = "No matching passage."; body.className = "empty"; }
            article.append(text("h3", source.title), body);
            columns.append(article);
        }
    }

    async function show(index, input = {}) {
        clearTimeout(timer);
        const ticket = ++version;
        $("error").hidden = true;
        try {
            const reply = await bridge.call("practice", { step:index, ...input });
            if (ticket !== version) return;
            if (!reply?.ok) throw new Error(reply?.message || "Example unavailable");
            const entering = step !== reply.step;
            step = reply.step;
            if (entering) {
                main.hidden = false;
                main.dataset.step = step;
                $("title").textContent = reply.title;
                $("description").textContent = reply.intro;
                $("number").textContent = step > 0 && step < 4 ? "0" + step : "";
                $("chapter").textContent = step ? chapters[step].textContent : "Welcome to Epoch Next";
                $("chapters").hidden = false;
                chapters.forEach((button, i) => button.setAttribute("aria-current", i === step ? "step" : "false"));
                areas.forEach((id, i) => { $(id).hidden = i !== step; });
                if (step === 4 && reply.private) {
                    $("finish").hidden = true;
                    $("art").hidden = false;
                }
                $("previous").hidden = step === 0;
                $("done").hidden = step !== 4;
                $("next").hidden = step === 4;
                $("nextLabel").textContent = step ? "Next" : "Take the tour";
                if (step === 2) $("sample").scrollTop = 0;
                window.scrollTo(0,0);
                if (step > 0) $("title").focus({preventScroll:true});
            }
            if (step === 1) commands(reply.content);
            if (step === 2) reader(reply.content);
            if (step === 3) compare(reply.content);
        } catch (error) {
            if (ticket !== version) return;
            $("error").textContent = error.message;
            $("error").hidden = false;
            if (step === 2) choice = null;
        }
    }
    $("previous").onclick = () => show(step - 1);
    $("next").onclick = () => show(step + 1);
    chapters.forEach(button => button.onclick = () => show(+button.value));
    for (const button of document.querySelectorAll(".topics button"))
        button.onclick = () => show(3, { query:button.textContent });
    for (const field of [$("topic"), $("command")]) {
        field.oninput = () => {
            ++version;
            clearTimeout(timer);
            timer = setTimeout(() => show(step, { query:field.value }), 75);
        };
        field.onkeydown = event => {
            if (event.key === "Enter" && !event.isComposing) {
                clearTimeout(timer);
                show(step, { query:field.value });
            }
        };
    }
    document.addEventListener("keydown", event => {
        if (step < 0 || event.defaultPrevented || event.isComposing || event.shiftKey ||
            event.ctrlKey || event.altKey || event.metaKey || event.target instanceof HTMLInputElement ||
            !document.getSelection().isCollapsed) return;
        if (event.key === "ArrowRight" && step < 4) show(step + 1);
        else if (event.key === "ArrowLeft" && step > 0) show(step - 1);
        else return;
        event.preventDefault();
    });
    if (!navigator.platform.includes("Mac")) $("shortcut").textContent = "Ctrl K";
    show(0);
})();
