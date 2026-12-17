/*
 * Copyright (c) 2026-present, the Epoch Next developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

(() => {
    "use strict";
    const tag = (name, cls, text) => {
        const node = document.createElement(name);
        node.className = cls;
        if (text != null) node.textContent = text;
        return node;
    };
    const graphic = (name, fields) => {
        const node = document.createElementNS("http://www.w3.org/2000/svg", name);
        for (const [key, value] of Object.entries(fields)) node.setAttribute(key, value);
        return node;
    };

    // Values, units, ordering and coordinates all come from the Rust calculation.
    // The drawing never treats column names, series labels or file contents as markup.
    function draw(container, data, compact = false) {
        const { stats, plot } = data;
        container.replaceChildren();
        const points = stats?.points;
        const line = data.recipe?.line ?? data.line;
        if (!points?.length || !plot || plot.points.length !== points.length) return;
        const block = tag("div", "dataPlot" + (compact ? " small" : "") + (line ? " line" : ""));
        block.setAttribute("role", "figure");
        block.setAttribute("aria-label", data.title);
        const description = i => points[i].name + " · " + points[i].display + " · " + points[i].samples + (points[i].samples === 1 ? " row" : " rows");
        if (line) {
            const graph = tag("div", "dataGraph");
            const svg = graphic("svg", { viewBox:"0 0 1000 1000", preserveAspectRatio:"none", "aria-hidden":"true" });
            const path = plot.points.map(p => p.x + "," + p.y).join(" ");
            const zero = 1000 - plot.zero;
            svg.append(
                graphic("polyline", { class:"wash", points:"0," + zero + " " + path + " 1000," + zero }),
                graphic("line", { x1:0, x2:1000, y1:zero, y2:zero, class:"zero", "vector-effect":"non-scaling-stroke" }),
                graphic("polyline", { class:"stroke", points:path, "vector-effect":"non-scaling-stroke" })
            );
            graph.append(svg);
            const label = tag("div", "readout");
            const show = i => {
                label.replaceChildren(tag("span","", points[i].name),tag("b","",points[i].display));
                label.title = description(i);
            };
            for (const [i, point] of plot.points.entries()) {
                const dot = tag("span", "point");
                dot.style.left = (point.x / 10) + "%";
                dot.style.top = (point.y / 10) + "%";
                dot.title = description(i);
                dot.setAttribute("aria-label", dot.title);
                dot.tabIndex = 0;
                dot.onmouseenter = dot.onfocus = dot.onclick = () => show(i);
                graph.append(dot);
            }
            show(points.length - 1);
            const bottom = tag("div", "dataAxis");
            bottom.append(tag("span","",points[0].name),label);
            if (points.length > 1) bottom.append(tag("span","",points[points.length - 1].name));
            block.append(graph,bottom);
        } else {
            const bars = tag("div", "dataBars");
            for (const [i, item] of points.entries()) {
                const entry = tag("div","dataEntry");
                entry.title = description(i);
                const mark = tag("div","dataTrack");
                const point = plot.points[i];
                const fill = tag("span",point.negative ? "negative" : "positive");
                fill.style.left = (point.left / 10) + "%";
                fill.style.width = (point.width / 10) + "%";
                const zero = tag("i","base");
                zero.style.left = (plot.zero / 10) + "%";
                mark.append(fill,zero);
                entry.append(tag("span","key",item.name),mark,tag("b","",item.display));
                bars.append(entry);
            }
            block.append(bars);
        }
        container.append(block);
    }
    globalThis.epochDataChart = Object.freeze({ draw });
})();
