/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const $ = id => document.getElementById(id);
    const api = epoch.scoped("visualizer");
    const reduced = matchMedia("(prefers-reduced-motion: reduce)");
    const scripts = new Map();
    const sceneFiles = {
        orbit: ["orbit"], constellation: ["constellation"], "glyph-rain": ["glyph-rain"],
        ink: ["ink"], kaleidoscope: ["kaleidoscope"], "liquid-metal": ["liquid-metal"],
        paradox: ["paradox", "paradox-act2", "paradox-act3", "paradox-act4", "paradox-act5", "paradox-act6", "paradox-join"],
        topography: ["topography"], tunnel: ["tunnel"], vinyl: ["vinyl"],
    };
    let view, look, designs, still, last, source;
    let paused = false, disposed = false, applying = 0, cycle = 0;
    let timer, hideTimer, resizeTimer, quietSince;
    let keyboard = false, mini = false;
    let hasLyrics = false, missingClock = false;

    async function call(name, data) {
        const result = await api.call(name, data || {});
        if (!result?.ok) throw new Error(result?.message || "The visualizer is unavailable.");
        return result;
    }
    function notice(message) {
        $("notice").textContent = message || "";
        $("notice").hidden = !message;
    }
    function fail(error) { notice(error.message || "The visualizer is unavailable."); }
    function icon(button, name, label) {
        button.querySelector("use").setAttribute("href", "#" + name);
        button.title = label;
        button.setAttribute("aria-label", label);
    }
    function reveal() {
        document.body.classList.remove("immersed");
        clearTimeout(hideTimer);
        if (!source || paused || keyboard || document.querySelector("dialog[open]") || !$("notice").hidden) return;
        hideTimer = setTimeout(() => document.body.classList.add("immersed"), mini ? 2150 : 3750);
    }
    function cue(value) {
        $("sung").textContent = value?.sung || "";
        $("remaining").textContent = value?.remaining || "";
        $("following").textContent = value?.next || "";
        $("caption").hidden = !value || !(value.sung || value.remaining || value.next);
    }
    function lyricsState(count = 0, shift = 0) {
        hasLyrics = count > 0;
        if (missingClock && source && !paused) $("subtitle").textContent = source.host;
        missingClock = false;
        $("lyrics").setAttribute("aria-pressed", String(hasLyrics));
        $("clearLyrics").hidden = $("shift").hidden = !hasLyrics;
        $("applyLyrics").textContent = hasLyrics ? "Update" : "Show lyrics";
        $("delay").textContent = (shift > 0 ? "+" : "") + (shift / 1000).toFixed(2) + "s";
        $("lyricsStatus").hidden = true;
        if (!hasLyrics) {
            $("lrc").value = "";
            cue(null);
        }
    }
    function lyricError(message) {
        $("lyricsStatus").hidden = !message;
        $("lyricsStatus").textContent = message || "";
    }
    async function setLyrics(request) {
        const selected = source;
        try {
            const result = await call("lyrics", request);
            if (source !== selected) return;
            lyricsState(result.count, result.shift);
            if (request.text !== undefined) {
                cue(null);
                $("lyricsPanel").close();
                if (paused && hasLyrics) pause();
            }
        } catch (error) { lyricError(error.message); }
    }
    function resource(file) {
        if (!scripts.has(file)) {
            scripts.set(file, new Promise((resolve, reject) => {
                const script = document.createElement("script");
                script.src = "resource://ladybird/about-pages/visualizer/" + file + ".js";
                script.onload = resolve;
                script.onerror = () => {
                    scripts.delete(file);
                    reject(new Error("Couldn’t load the design. Select another one."));
                };
                document.head.append(script);
            }));
        }
        return scripts.get(file);
    }
    function paint() {
        if (!view?.design || document.hidden || disposed) return;
        view.render(last.audio, last.time);
        if (view.needsFallback) notice("This design needs WebGL 2.");
    }
    function intensity(amount) {
        $("intensity").value = amount;
        $("amount").textContent = amount + "%";
        $("intensity").parentElement.style.setProperty("--value", ((amount - 30) / 140 * 100) + "%");
        EpochViz.setIntensity(amount / 100);
    }
    async function apply(next) {
        if (look && Object.keys(next).every(key => look[key] === next[key])) return;
        const request = ++applying;
        look = next;
        intensity(look.intensity);
        $("calm").setAttribute("aria-pressed", String(look.calm || reduced.matches));
        $("calm").disabled = reduced.matches;
        $("calm").title = reduced.matches ? "Reduced motion is on in system settings" : "Soften motion and suppress flashes";
        $("designName").textContent = designs.find(([id]) => id === look.design)[1];
        for (const button of $("designs").children) button.setAttribute("aria-pressed", String(button.value === look.design));
        for (const button of $("palettes").children) button.setAttribute("aria-pressed", String(button.value === look.palette));
        EpochViz.setPalette(look.palette);
        if (document.hidden) return;
        for (const file of sceneFiles[look.design]) {
            await resource(file);
            if (request !== applying || disposed || document.hidden) return;
        }
        const design = EpochViz.getDesign(look.design);
        if (!design) throw new Error("This design is unavailable.");
        if (view.design !== design) view.set(design);
        paint();
        $("stage").dataset.design = design.id;
    }
    function change(patch) {
        if (!look) return;
        notice();
        const previous = look;
        call("look", { look: { ...look, ...patch } }).then(result => apply(result.look)).catch(error => {
            if (previous === look) {
                intensity(look.intensity);
            }
            fail(error);
        });
    }
    function step(diff) {
        const index = designs.findIndex(([id]) => id === look.design);
        change({ design: designs[(index + designs.length + diff) % designs.length][0] });
    }
    function running() { return source && !paused && !document.hidden && !disposed; }
    function schedule(delay, generation) {
        if (!running() || cycle !== generation) return;
        timer = setTimeout(() => tick(generation), delay);
    }
    async function tick(generation) {
        if (cycle !== generation || !running()) return;
        const before = performance.now();
        const calm = reduced.matches || look.calm;
        try {
            const frame = await call("next", { reduce: reduced.matches });
            if (cycle !== generation || !running()) return;
            if (frame.quiet) {
                quietSince ??= before;
                if (before - quietSince > 900 && !$("subtitle").textContent.startsWith("Waiting")) {
                    $("subtitle").textContent = "Waiting for audio · " + source.host;
                    $("caption").hidden = true;
                }
                return schedule(185, generation);
            }
            if (!frame.skip) {
                if (quietSince != null) {
                    quietSince = null;
                    $("subtitle").textContent = source.host;
                    if (hasLyrics && $("caption").textContent.trim()) $("caption").hidden = false;
                }
                if (hasLyrics && frame.timed !== undefined) {
                    if (missingClock !== !frame.timed) {
                        missingClock = !frame.timed;
                        $("subtitle").textContent = missingClock ? "No playback time · " + source.host : source.host;
                        lyricError(missingClock ? "This tab doesn’t report playback time. Lyrics will wait for a player with a timeline." : "");
                    }
                    if ("cue" in frame) cue(frame.cue);
                }
                last = frame;
                paint();
                if (view.needsFallback) return pause();
            }
            schedule(Math.max(5, (calm ? 67 : mini ? 42 : 34) - (performance.now() - before)), generation);
        } catch (error) {
            if (cycle === generation) {
                stop();
                fail(error);
            }
        }
    }
    function interrupt() {
        ++cycle;
        clearTimeout(timer);
        quietSince = null;
    }
    function suspend() {
        interrupt();
        if (source) call("suspend").catch(() => {});
    }
    function pause() {
        if (!source) return;
        paused = !paused;
        icon($("freeze"), paused ? "play" : "pause", paused ? "Resume animation (Space)" : "Pause animation (Space)");
        $("subtitle").textContent = paused ? "Paused · " + source.host : source.host;
        if (paused) suspend();
        else schedule(0, cycle);
        reveal();
    }
    function showSource(tab) {
        interrupt();
        source = tab;
        paused = false;
        document.body.toggleAttribute("data-playing", !!source);
        $("intro").hidden = !!tab;
        $("source").hidden = !tab;
        $("title").textContent = tab?.title || "";
        $("subtitle").textContent = tab?.host || "";
        $("change").hidden = $("lyrics").hidden = !tab?.id || mini;
        $("float").hidden = !tab?.id;
        $("visit").hidden = !mini || !tab?.id;
        if (mini) icon($("float"), "returnIcon", "Return to full visualizer");
        if ($("lyricsPanel").open) $("lyricsPanel").close();
        lyricsState();
        $("stop").title = mini ? "Close mini window" : tab?.id ? "Disconnect" : "End preview";
        $("stop").setAttribute("aria-label", $("stop").title);
        icon($("freeze"), "pause", "Pause animation (Space)");
        notice();
        reveal();
        if (tab) schedule(0, cycle);
        else {
            last = still;
            paint();
        }
    }
    function stop() {
        showSource(null);
        call("stop").catch(fail);
    }
    async function launch(request) {
        keyboard = false;
        showSource(request.tab);
        if (request.lyrics) lyricsState(request.lyrics.count, request.lyrics.shift);
        if (request.message) notice(request.message);
        await apply(request.look);
    }
    async function move() {
        $("float").disabled = true;
        try {
            await call(mini ? "expand" : "float", { design: look.design });
            if (!mini) {
                showSource(null);
                if (document.fullscreenElement) await document.exitFullscreen();
            }
        } finally {
            $("float").disabled = false;
        }
    }
    function button(container, label, value, click) {
        const b = document.createElement("button");
        b.type = "button";
        b.value = value;
        b.title = label;
        b.setAttribute("aria-label", label);
        b.onclick = click;
        $(container).append(b);
        return b;
    }
    async function choose() {
        notice();
        const { items } = await call("list");
        $("tabs").replaceChildren();
        for (const tab of items) {
            const b = button("tabs", tab.title + " · " + tab.host, tab.id, () => {
                $("picker").close();
                call("attach", { id: tab.id }).then(result => showSource(result.tab)).catch(fail);
            });
            b.className = "entry";
            const text = document.createElement("div");
            for (const value of [tab.title, tab.host]) {
                const line = document.createElement("span");
                line.textContent = value;
                text.append(line);
            }
            b.append(document.querySelector(".mark").cloneNode(true), text);
        }
        $("blank").hidden = !!items.length;
        if (!$("picker").open) $("picker").showModal();
        reveal();
    }
    function fullscreen() {
        if (document.fullscreenElement) document.exitFullscreen().catch(fail);
        else document.documentElement.requestFullscreen().catch(fail);
    }
    function controls(palettes) {
        designs.forEach(([id, name], i) => {
            const b = button("designs", name, id, () => {
                $("gallery").close();
                change({ design: id });
            });
            const count = document.createElement("span");
            count.textContent = String(i + 1).padStart(2, "0");
            b.append(count, name);
        });
        for (const id of palettes) {
            const palette = EpochViz.PALETTE_MAP[id];
            const b = button("palettes", palette.name, id, () => change({ palette: id }));
            const chip = document.createElement("span");
            const [a,bg,,c] = palette.colors;
            chip.style.background = "linear-gradient(135deg," + bg + " 10%," + a + " 52%," + c + " 95%)";
            b.append(chip);
        }
        for (const b of document.querySelectorAll("[data-dismiss]")) b.onclick = () => b.closest("dialog").close();
        for (const d of document.querySelectorAll("dialog")) d.onclose = reveal;
        $("choose").onclick = $("change").onclick = $("refreshTabs").onclick = () => choose().catch(fail);
        $("preview").onclick = () => call("preview").then(() => showSource({ title: "Motion preview", host: "Silent" })).catch(fail);
        $("stop").onclick = () => mini ? call("dismiss").catch(fail) : stop();
        $("float").onclick = () => move().catch(fail);
        $("visit").onclick = () => call("visit").catch(fail);
        $("freeze").onclick = pause;
        $("lyrics").onclick = () => {
            $("lyricsPanel").showModal();
            if (!missingClock) lyricError("");
            reveal();
        };
        $("applyLyrics").onclick = () => $("lrc").value.trim()
            ? setLyrics({ text: $("lrc").value }) : lyricError("Paste timed LRC text first.");
        $("clearLyrics").onclick = () => setLyrics({ text: "" });
        $("earlier").onclick = () => setLyrics({ adjust: -250 });
        $("later").onclick = () => setLyrics({ adjust: 250 });
        $("delay").onclick = () => setLyrics({ adjust: 0 });
        $("next").onclick = () => step(1);
        $("previous").onclick = () => step(-1);
        $("design").onclick = () => { if (mini) step(1); else $("gallery").showModal(); reveal(); };
        if (mini) {
            $("design").removeAttribute("aria-haspopup");
            $("design").title = "Next design";
        }
        $("calm").onclick = () => change({ calm: !look.calm });
        $("intensity").oninput = () => intensity(Number($("intensity").value));
        $("intensity").onchange = () => change({ intensity: Number($("intensity").value) });
        $("fullscreen").onclick = fullscreen;
        document.onfullscreenchange = () => icon($("fullscreen"), document.fullscreenElement ? "shrink" : "full",
            document.fullscreenElement ? "Exit full screen (F)" : "Full screen (F)");
        document.addEventListener("pointermove", () => { keyboard = false; reveal(); });
        document.addEventListener("pointerdown", () => { keyboard = false; reveal(); });
        document.addEventListener("keydown", event => {
            keyboard = event.key === "Tab";
            reveal();
            if (event.ctrlKey || event.metaKey || event.altKey || event.repeat || document.querySelector("dialog[open]") || event.target.matches?.("input")) return;
            if (event.key === "ArrowRight") step(1);
            else if (event.key === "ArrowLeft") step(-1);
            else if (event.key === "ArrowUp" || event.key === "ArrowDown") {
                const delta = event.key === "ArrowUp" ? -1 : 1;
                change({ palette: palettes[(palettes.indexOf(look.palette) + palettes.length + delta) % palettes.length] });
            }
            else if (event.key === " " && !event.target.matches?.("button")) pause();
            else if (event.key.toLowerCase() === "f") mini ? move().catch(fail) : fullscreen();
            else if (mini && event.key === "Escape") call("dismiss").catch(fail);
            else return;
            event.preventDefault();
        });
        document.addEventListener("visibilitychange", () => {
            if (document.hidden) {
                suspend();
                ++applying;
                if (view.design) {
                    view.set(null);
                    EpochVizGL.ensureSize(1, 1);
                }
            } else {
                interrupt();
                const current = look;
                look = null;
                apply(current).catch(fail);
                // Request the first frame inside the visibility event so that
                // waking the scene doesn't depend on a timer. Later frames
                // still use the normal rate limit.
                void tick(cycle);
            }
        });
        window.addEventListener("resize", () => {
            clearTimeout(resizeTimer);
            resizeTimer = setTimeout(paint, 80);
        });
        reduced.onchange = () => {
            const current = look;
            look = null;
            apply(current).catch(fail);
        };
        window.addEventListener("pagehide", event => {
            suspend();
            if (!event.persisted) {
                disposed = true;
                clearTimeout(hideTimer);
                clearTimeout(resizeTimer);
                view.destroy();
            }
        });
    }
    async function start() {
        const data = await call("open");
        designs = data.designs;
        still = last = { audio: data.still, time: 0 };
        mini = !!data.launch?.mini;
        document.body.toggleAttribute("data-mini", mini);
        const mode = mini ? "mini" : "full";
        view = new EpochViz.View($("canvas"), null, { directGL: true, mode, quality: mode });
        controls(data.palettes);
        api.on("changed", next => apply(next).catch(fail));
        api.on("launch", request => launch(request).catch(fail));
        api.on("disconnected", reason => { showSource(null); notice(reason); });
        $("controls").hidden = $("intro").hidden = false;
        if (data.launch) await launch(data.launch);
        else await apply(data.look);
    }
    start().catch(fail);
})();
