/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

"use strict";
window.epochDashboardActivity = ({ $, el, key, action, call, mutate, openDialog, failed, confirm }) => {
    const panel = $("habitPanel");
    let edit, selected, owner, timer, version = 0;
    function suspend() {
        clearTimeout(timer);
        ++version;
    }
    function stats(data, item) {
        const focus = item.id === "focus";
        const stat = (title, value) => {
            const node = el("div", "");
            node.append(el("small", "", title), el("strong", "", value));
            return node;
        };
        const days = value => value + (value === 1 ? " day" : " days");
        $("habitStats").replaceChildren(stat("Streak", days(item.current)), stat("Best", days(item.best)), stat("Last 28 days", item.month + " / 28"));
        const labels = data.days.slice(-7).map(d => el("small", "", d.name));
        $("habitLabels").replaceChildren(...labels);
        $("habitGrid").replaceChildren(...data.days.map((d, index) => {
            const dot = el("span", item.marks[index] ? "marked" : "");
            const session = d.sessions === 1 ? " session" : " sessions";
            dot.title = d.label + " · " + (focus ? d.sessions + session + " · " + d.minutes + " min" : item.marks[index] ? "Done" : "No check-in");
            if (focus && !d.sessions && d.partial) {
                dot.className = "partial";
                dot.title += " · " + d.partial + " min unfinished";
            }
            return dot;
        }));
        $("habitDates").replaceChildren(el("span", "", data.days[0].label), el("span", "", "Today"));
        $("habitTotals").hidden = !focus;
        if (focus) {
            $("habitTotals").replaceChildren(el("strong", "", "Past seven days"),
                el("span", "", data.sessions + (data.sessions === 1 ? " complete session" : " complete sessions") + " · " + data.minutes + " min"),
                el("span", "", data.partial + " min in unfinished sessions"));
        }
        $("habitHint").textContent = focus ? "Finish a timer to mark a day. Your best streak covers the past 400 days." :
            "Check off the last seven days on your dashboard. Streaks count up to 400 days.";
    }
    function show(item, token, data) {
        selected = item;
        edit = token;
        const focus = item?.id === "focus";
        $("habitTitle").textContent = focus ? "Focus history" : item ? "Habit history" : "New habit";
        $("habitField").hidden = $("habitName").disabled = focus;
        $("habitName").value = focus ? "" : item?.name || "";
        $("habitRemove").hidden = !item || focus;
        $("habitSave").hidden = focus;
        panel.querySelector("[data-cancel]").textContent = focus ? "Done" : "Cancel";
        $("habitProgress").hidden = !item;
        if (item) stats(data, item);
        openDialog(panel);
        if (!focus) $("habitName").focus();
    }
    $("addHabit").onclick = () => show(null, key());
    $("focusLog").onclick = action(async () => {
        const token = key();
        const data = await call("activity", token);
        if (token.revision === key().revision && !document.querySelector("dialog[open]"))
            show(data.items.at(-1), token, data);
    });
    $("habitForm").onsubmit = action(async () => {
        if (selected?.id === "focus") return;
        await mutate(selected ? "habitRename" : "habitAdd", { item:selected?.id, name:$("habitName").value }, edit);
        panel.close();
    });
    $("habitRemove").onclick = () => {
        if (!selected || selected.id === "focus") return;
        panel.close();
        confirm("habitRemove", {item:selected.id}, "Remove “" + selected.name + "”?", "This also removes its check-in history.", "Remove", edit);
    };
    function paint(data, token) {
        const recent = data.days.slice(-7);
        $("addHabit").disabled = data.full;
        $("habitWeek").replaceChildren(el("span", "", "Past week"), ...recent.map(d => {
            const day = el("span", "", d.name.slice(0, 1));
            day.title = d.label;
            return day;
        }));
        const previous = document.activeElement?.dataset?.check;
        let target;
        $("habitRows").replaceChildren(...data.items.map(item => {
            const auto = item.id === "focus";
            const strip = el("div", "habitStrip");
            const label = el("button", "habitName", item.name);
            label.title = item.name + " · " + item.week + " / 7 days";
            label.onclick = () => show(item, token, data);
            strip.append(label);
            item.marks.slice(-7).forEach((done, i) => {
                const day = recent[i];
                const mark = el(auto ? "span" : "button", "habitMark");
                mark.title = item.name + " · " + day.label + (auto ? " · " + day.minutes + " min" : "");
                mark.dataset.filled = String(done);
                if (!auto) {
                    mark.setAttribute("aria-label", mark.title);
                    mark.setAttribute("aria-pressed", String(done));
                    mark.dataset.check = item.id + day.id;
                    if (mark.dataset.check === previous) target = mark;
                    mark.onclick = action(() => mutate("habitToggle", { item:item.id, day:day.id }, token));
                } else {
                    mark.setAttribute("role", "img");
                    mark.setAttribute("aria-label", mark.title);
                    if (day.partial && !done) mark.classList.add("partial");
                }
                strip.append(mark);
            });
            return strip;
        }));
        target?.focus({preventScroll:true});
    }
    function render(board) {
        suspend();
        const seq = version;
        const active = board.widgets.includes("habits");
        if (owner !== board.id || !active) {
            $("habitRows").replaceChildren();
            $("habitWeek").replaceChildren();
            owner = board.id;
        }
        if (!active || document.hidden) return;
        const token = key();
        call("activity", token).then(data => {
            if (version !== seq || document.hidden || key().revision !== token.revision) return;
            paint(data, token);
            // There is no polling. The next possible change is the timer
            // deadline (even if its card is hidden) or local midnight.
            if (data.refresh != null) timer = setTimeout(() => render(board), data.refresh);
        }).catch(error => { if (version === seq) failed(error); });
    }
    return { render, suspend };
};

window.epochFocusOptions = ({ $, key, action, call, mutate, openDialog }) => {
    const panel = $("focusPanel");
    let edit, timer;
    function lengthChanged() {
        const value = Number($("focusLength").value);
        for (const button of $("focusPresets").children)
            button.setAttribute("aria-pressed", String(value === Number(button.textContent)));
        const reset = timer.status === "paused" && timer.minutes !== value;
        if (timer.status === "running") return;
        $("focusBegin").textContent = timer.status === "paused" && !reset ? "Resume" : "Start focus";
        $("focusStatus").textContent = reset ? "Changing the duration resets this timer. History keeps the elapsed minutes separately." : "";
    }
    $("focusLength").oninput = lengthChanged;
    for (const button of $("focusPresets").children) button.onclick = () => {
        $("focusLength").value = button.textContent;
        lengthChanged();
    };
    const show = action(async () => {
        if (document.querySelector("dialog[open]")) return;
        edit = key();
        const data = await call("focusRead", edit);
        if (edit.revision !== key().revision || document.querySelector("dialog[open]")) return;
        timer = data.timer;
        const running = timer.status === "running";
        $("focusLength").value = timer.minutes;
        $("focusSites").value = data.sites.join("\n");
        $("focusQuiet").checked = data.quiet;
        $("focusPanels").checked = data.panels;
        for (const field of panel.querySelectorAll("textarea, input, #focusPresets button")) field.disabled = running;
        $("focusTitle").textContent = running ? "Focusing until " + data.until : "Focus settings";
        $("focusSave").textContent = running ? "End session" : "Save";
        $("focusSave").classList.toggle("danger", running);
        $("focusBegin").textContent = running ? "Pause" : "Start focus";
        $("focusStatus").textContent = running ? "Pause to change settings." : "";
        panel.querySelector("[data-cancel]").textContent = running ? "Close" : "Cancel";
        lengthChanged();
        openDialog(panel);
    });
    function update(start) {
        return action(async () => {
            if (timer.status === "running") {
                await mutate("timer", {command:start ? "pause" : "reset"}, edit);
            } else {
                await mutate(start ? "focusStart" : "focusConfigure", {
                    minutes:Number($("focusLength").value), sites:$("focusSites").value,
                    quiet:$("focusQuiet").checked, panels:$("focusPanels").checked
                }, edit);
            }
            panel.close();
        });
    }
    $("focusSave").onclick = update(false);
    $("focusForm").onsubmit = update(true);
    $("focusOptions").onclick = show;
    $("focusSleep").onclick = action(() => call("focusSleep"));
    return { show };
};
