/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";

// Rust returns the dates, offsets, schedules, positions and meeting result.
// Keep only the visible page's controls and in-progress edits here.
window.epochDashboardTime = ({ $, el, key, action, call, mutate, openDialog, empty, failed }) => {
    let board, live, editor, selection, editing, removing, preview;
    let generation = 0, lookup = 0, plan = 0;
    let tick, search, scrub;
    const option = (name, value) => {
        const node = el("option", "", name);
        node.value = value;
        return node;
    };
    const visible = () => board && !document.hidden && (board.widgets.includes("clocks") || board.widgets.includes("countdown"));
    function cityRow(zone, rail = false) {
        const row = el("div", "cityRow");
        row.title = zone.zone + " · " + zone.date + " · " + zone.offset;
        const mark = el("i", "cityPhase " + zone.phase);
        mark.setAttribute("aria-hidden", "true");
        const identity = el("span", "cityName");
        const day = rail ? zone.date : zone.local ? "Local" : zone.relative;
        identity.append(el("strong", "", zone.name), el("small", "", day + " · " + zone.offset));
        row.append(mark, identity);
        if (rail) {
            const bar = el("div", "cityRail");
            const pointer = el("i");
            pointer.style.left = zone.position + "%";
            bar.append(pointer);
            bar.dataset.office = String(zone.office);
            bar.title = "Weekday hours 09:00 to 17:00";
            row.append(bar);
        }
        row.append(el("time", "", zone.time));
        return row;
    }
    function draw(cards) {
        $("clockRows").replaceChildren(...cards.rows.map(zone => cityRow(zone)));
        if (cards.rows.length === 1) {
            const add = el("button", "addCities", "Add cities");
            add.onclick = cities;
            $("clockRows").append(add);
        }
        const list = cards.events.map(event => {
            const row = el("button", "countEntry");
            row.title = event.local;
            row.dataset.event = event.event;
            row.dataset.past = String(event.past);
            row.onclick = () => countdown(event);
            row.append(el("strong", "", event.name), el("time", "", event.display), el("small", "", event.detail));
            const progress = el("span", "countTrack");
            const indicator = el("i");
            indicator.style.width = event.progress + "%";
            progress.append(indicator);
            row.append(progress);
            return row;
        });
        if (!list.length) list.push(empty("Keep an upcoming date in view.", "Add a countdown", () => countdown()));
        $("countRows").replaceChildren(...list);
        $("countNew").disabled = cards.events.length >= cards.eventLimit;
        $("clockCities").disabled = $("clockPlan").disabled = false;
    }
    async function refresh() {
        clearTimeout(tick);
        const cycle = ++generation;
        if (!visible()) return;
        try {
            const next = await call("clockRead", key());
            if (cycle !== generation || !visible()) return;
            live = next;
            draw(live);
            tick = setTimeout(refresh, live.delay);
        } catch (error) {
            if (cycle !== generation) return;
            for (const id of ["clockRows", "countRows"])
                $(id).replaceChildren(empty("Couldn’t load local time.", "Retry", refresh));
        }
    }
    function render(next) {
        if (next !== board) {
            live = undefined;
            $("clockCities").disabled = $("clockPlan").disabled = $("countNew").disabled = true;
            if (board?.id !== next.id) {
                $("clockRows").replaceChildren();
                $("countRows").replaceChildren();
                for (const id of ["compareTimes", "citiesPanel", "countPanel"])
                    if ($(id).open) $(id).close();
            }
        }
        board = next;
        void refresh();
    }
    document.addEventListener("visibilitychange", () => {
        ++generation;
        clearTimeout(tick);
        if (document.hidden) {
            ++lookup; ++plan;
            clearTimeout(search); clearTimeout(scrub);
        } else {
            // The dashboard refreshes its current board on visibility.
            // A dialog deliberately delays that refresh until it closes.
            if (document.querySelector("dialog[open]")) void refresh();
            if ($("citiesPanel").open) findCities();
        }
    });

    function selected() {
        $("cityPins").replaceChildren(...selection.map(city => {
            const remove = el("button", "cityPin", city.name + (city.available === false ? " · unavailable" : ""));
            remove.title = "Remove " + city.zone;
            remove.setAttribute("aria-label", remove.title);
            remove.append(el("span", "", "×"));
            remove.onclick = () => {
                selection = selection.filter(item => item.zone !== city.zone);
                selected();
                findCities();
            };
            return remove;
        }));
    }
    function findCities() {
        const cycle = ++lookup;
        clearTimeout(search);
        search = setTimeout(async () => {
            if (document.hidden || !$("citiesPanel").open) return;
            try {
                const results = await call("clockZones", { ...editor, query:$("citySearch").value });
                if (cycle !== lookup || !$("citiesPanel").open || !live) return;
                const rows = results.items.map(city => {
                    const row = el("button", "cityOption");
                    row.dataset.zone = city.zone;
                    const chosen = selection.some(item => item.zone === city.zone);
                    const local = city.zone === live.local;
                    row.dataset.local = String(local);
                    row.setAttribute("aria-pressed", String(chosen));
                    row.disabled = local || (!chosen && selection.length >= live.max);
                    const name = el("span", "cityName");
                    name.append(el("strong", "", city.name), el("small", "", city.zone + " · " + city.offset));
                    row.append(name, el("time", "", city.time), el("span", "symbol", local ? "Local" : chosen ? "" : "+"));
                    row.onclick = () => {
                        row.disabled = true;
                        selection = chosen ? selection.filter(item => item.zone !== city.zone) : [...selection,city];
                        selected();
                        findCities();
                    };
                    return row;
                });
                $("cityMatches").replaceChildren(...(rows.length ? rows : [empty("No matching time zone.")]));
            } catch (error) { if (cycle === lookup) failed(error); }
        }, 75);
    }
    function cities() {
        if (!live) return;
        editor = key();
        selection = live.pins.slice();
        $("cityHelp").textContent = "Local time in " + live.zone + " stays first. Pin up to " + live.max + " other cities.";
        $("citySearch").value = "";
        $("cityMatches").replaceChildren();
        selected();
        openDialog($("citiesPanel"));
        $("citySearch").focus();
        findCities();
    }
    $("clockCities").onclick = cities;
    $("citySearch").oninput = findCities;
    $("citySave").onclick = action(async () => {
        await mutate("clockSet", {cities:selection.map(item => item.zone)}, editor);
        $("citiesPanel").close();
    });

    function showPreview(frame) {
        preview = frame;
        $("meetingDay").replaceChildren(...frame.days.map(day => option(day.caption,day.id)));
        $("meetingDay").value = frame.day;
        $("meetingTime").textContent = frame.time;
        $("meetingRange").value = frame.minute;
        $("meetingRange").setAttribute("aria-valuetext", frame.time);
        $("meetingFold").hidden = !frame.repeated;
        $("meetingLater").checked = frame.later;
        $("meetingHere").textContent = frame.zone;
        $("timeRows").replaceChildren(...frame.rows.map(row => cityRow(row,true)));
        $("timeSummary").textContent = frame.office;
        $("clockUse").hidden = !frame.future || frame.events.length >= frame.eventLimit;
        $("clockUse").disabled = false;
        $("clockOverlap").disabled = frame.rows.length < 2;
        $("compareTimes").querySelector(".feedback").hidden = true;
    }
    function planTime(fields) {
        clearTimeout(scrub);
        const cycle = ++plan;
        $("clockUse").disabled = true;
        scrub = setTimeout(async () => {
            if (document.hidden || !$("compareTimes").open) return;
            try {
                const frame = await call("clockRead", { ...editor, ...fields });
                if (cycle === plan && $("compareTimes").open) showPreview(frame);
            } catch (error) {
                if (cycle !== plan || !$("compareTimes").open) return;
                showPreview(preview);
                failed(error);
            }
        },35);
    }
    $("clockPlan").onclick = () => {
        if (!live) return;
        ++plan;
        editor = key();
        showPreview(live);
        openDialog($("compareTimes"));
    };
    $("clockLive").onclick = () => planTime({});
    $("clockOverlap").onclick = () => planTime({overlap:true});
    const previewFields = () => ({ day:$("meetingDay").value, minute:Number($("meetingRange").value), later:$("meetingLater").checked });
    $("meetingDay").onchange = $("meetingRange").oninput = $("meetingLater").onchange = () => planTime(previewFields());
    $("clockUse").onclick = () => {
        $("compareTimes").close();
        countdown(undefined, preview);
    };

    function countdown(item, meeting) {
        if (!live) return;
        editor = key();
        editing = item;
        removing = false;
        $("countTitle").textContent = item ? "Edit countdown" : "New countdown";
        $("countDelete").hidden = !item;
        $("countDelete").textContent = "Remove";
        $("countName").value = item?.name || "";
        $("countDate").value = item?.date || meeting?.day || live.days[1].id;
        $("countTime").value = item?.time || meeting?.time || "09:00";
        $("countLater").checked = Boolean(item?.later || meeting?.later);
        const zones = new Map(live.rows.map(city => [city.zone,city.name + (city.local ? " · Local" : "")]));
        if (item && !zones.has(item.zone)) zones.set(item.zone,item.zone);
        $("countZone").replaceChildren(...Array.from(zones,([id,city]) => option(city,id)));
        $("countZone").value = item?.zone || live.local;
        openDialog($("countPanel"));
        $("countName").focus();
    }
    $("countNew").onclick = () => countdown();
    $("countForm").onsubmit = action(async () => {
        await mutate("countSet", { event:editing?.event, name:$("countName").value, date:$("countDate").value, time:$("countTime").value.slice(0,5), zone:$("countZone").value, later:$("countLater").checked }, editor);
        $("countPanel").close();
    });
    $("countDelete").onclick = action(async () => {
        if (!editing) return;
        if (!removing) {
            removing = true;
            $("countDelete").textContent = "Confirm removal";
            return;
        }
        await mutate("countRemove", {event:editing.event}, editor);
        $("countPanel").close();
    });
    return {render};
};
