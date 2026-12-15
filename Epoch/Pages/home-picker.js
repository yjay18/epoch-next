/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Static previews from TestHomeDesigns. The browser resolves Shuffle at navigation time.
window.homePicker = save => {
    "use strict";
    const $ = id => document.getElementById(id);
    const dialog = $("designs");
    const gallery = $("gallery-grid");
    const shape = $("gallery-shape");
    const still = $("gallery-still");
    const apply = $("gallery-apply");
    const cancel = $("gallery-cancel");
    const browse = $("browse-designs");
    const message = $("gallery-message");
    const options = $("home");
    let selection;
    let saving = false;

    const artwork = name => "resource://ladybird/about-pages/home-previews/" + name + ".png";
    const repaintShape = () => {
        gallery.querySelector('[data-scene="kinetic"] img').src = artwork("kinetic-" + shape.value);
    };
    function choose(id) {
        selection = id;
        for (const tile of gallery.children) {
            const active = tile.dataset.scene === id;
            tile.setAttribute("aria-pressed", String(active));
            tile.tabIndex = active ? 0 : -1;
        }
        $("gallery-kinetic").hidden = id !== "kinetic";
        $("gallery-note").textContent = id === "shuffle"
            ? "Cycle through all 17 Dotted designs, one per new tab."
            : "New tabs use this design. Open tabs keep theirs.";
    }
    function tile(option) {
        const id = option.value;
        const button = document.createElement("button");
        button.type = "button";
        button.dataset.scene = id;
        const preview = document.createElement("span");
        const images = id === "shuffle" ? ["murmuration", "eclipse", "terrain", "bloom"] : [id === "kinetic" ? "kinetic-" + shape.value : id];
        for (const scene of images) {
            const img = document.createElement("img");
            img.alt = "";
            img.src = artwork(scene);
            preview.append(img);
        }
        const label = document.createElement("span");
        label.textContent = option.textContent;
        button.append(preview, label);
        button.onclick = () => choose(id);
        return button;
    }
    function open() {
        if (dialog.open || saving || options.disabled) return;
        message.hidden = true;
        shape.replaceChildren(...Array.from($("home-shape").options, option => option.cloneNode(true)));
        shape.value = $("home-shape").value;
        still.checked = $("home-still").checked;
        gallery.replaceChildren(...Array.from(options.options, tile));
        choose(options.value);
        dialog.showModal();
        gallery.scrollTop = 0;
        gallery.querySelector('[aria-pressed="true"]').focus();
    }
    gallery.addEventListener("keydown", event => {
        const tiles = Array.from(gallery.children);
        const here = tiles.indexOf(event.target);
        if (here < 0 || event.altKey || event.metaKey || event.ctrlKey) return;
        const current = tiles[here];
        let index = here;
        if (event.key === "ArrowRight") index++;
        else if (event.key === "ArrowLeft") index--;
        else if (event.key === "Home") index = 0;
        else if (event.key === "End") index = tiles.length - 1;
        else if (event.key === "ArrowDown" || event.key === "ArrowUp") {
            const step = event.key === "ArrowDown" ? 1 : -1;
            const x = current.offsetLeft + current.offsetWidth / 2;
            let distance = Infinity;
            let targetRow;
            for (let i = here + step; tiles[i]; i += step) {
                const other = tiles[i];
                if (other.offsetTop === current.offsetTop) continue;
                if (targetRow !== undefined && other.offsetTop !== targetRow) break;
                targetRow = other.offsetTop;
                const delta = Math.abs(other.offsetLeft + other.offsetWidth / 2 - x);
                if (delta < distance) {
                    index = i;
                    distance = delta;
                }
            }
        } else return;
        event.preventDefault();
        if (tiles[index]) {
            choose(tiles[index].dataset.scene);
            tiles[index].focus();
        }
    });
    shape.onchange = repaintShape;
    apply.onclick = async () => {
        if (saving) return;
        saving = true;
        message.hidden = true;
        apply.disabled = cancel.disabled = gallery.inert = shape.disabled = still.disabled = true;
        const result = await save({ home: selection, home_shape: Number(shape.value), home_still: still.checked });
        saving = false;
        apply.disabled = cancel.disabled = gallery.inert = shape.disabled = still.disabled = false;
        if (result?.home === selection && !result.error) {
            dialog.close();
        } else {
            message.textContent = result?.error || "Could not save your Home design.";
            message.hidden = false;
        }
    };
    cancel.onclick = () => dialog.close();
    dialog.oncancel = event => { if (saving) event.preventDefault(); };
    dialog.onclose = () => {
        if (dialog.open) return;
        gallery.replaceChildren();
        if (location.hash === "#home") history.replaceState(null, "", location.href.split("#")[0]);
        browse.focus({ preventScroll: true });
    };
    browse.onclick = open;
    addEventListener("hashchange", () => { if (location.hash === "#home") open(); });
    return { ready() {
        if (!browse.disabled) return;
        browse.disabled = false;
        if (location.hash === "#home") open();
    } };
};
